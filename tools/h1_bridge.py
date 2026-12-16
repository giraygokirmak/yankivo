#!/usr/bin/env python3
"""Collect and independently validate bounded Yankivo H1 serial observations.

YKH+0x01 is development-only USB-UART framing. It is not a service, product
protocol, real-upstream proof, measured GPIO voltage, or acoustic evidence.
Bounded raw samples are captured before transmission, not streamed live at the
384,000-byte/s I2S rate. No secrets, transcripts, or third-party services are
used. The built-in self-test is always SYNTHETIC, never a hardware pass.
"""

import argparse
import binascii
import json
import math
import struct
import sys
import tempfile
import time
import wave
from collections import Counter
from datetime import datetime, timezone
from pathlib import Path
from typing import Dict, Iterable, List, Optional, Tuple

import serial

SYNC = b"YKH\x01"
HEADER_SIZE = 19
HEADER_FORMAT = "<4sHBBIIHB"
assert struct.calcsize(HEADER_FORMAT) == HEADER_SIZE
TAIL_SIZE = 4
SAMPLES = 1
RESULT = 2
TONE = 3
RAW_BLOCK_BYTES = 3840
RAW_BLOCK_COUNT = 10
LONG_BLOCK_COUNT = 100
LONG_BLOCK_BYTES = 640
SEQUENCE_BLOCK_COUNT = 500
SEQUENCE_BLOCK_BYTES = 320
SEQUENCE_RATE = 8000
CAPTURE_DONE = 1
TONE_DONE = 2
LONG_DONE = 3
ECHO_DONE = 4
PLAY_DONE = 5
SEQUENCE_DONE = 6
READ_TIMEOUT_S = 0.020
TERMINAL_QUIET_S = 0.100
RESPONSE_QUIET_S = TERMINAL_QUIET_S


class ChunkFeed:
    """Finite, one-chunk-per-read source for deterministic parser tests."""

    def __init__(self, chunks: Iterable[bytes]):
        self._chunks = iter(chunks)

    def read(self, _size: int) -> bytes:
        return next(self._chunks, b"")


class RecordError(ValueError):
    pass


class PassiveOpenSerial(serial.Serial):
    """On Windows, avoid pyserial's default-active DTR/RTS during port setup.

    The diagnostic fixture must not toggle CP210x bus-control lines with active
    defaults and then lower them. No electrical-reset cause is inferred here;
    a synthetic adapter and real serial traces establish only this host effect.
    """

    def open(self) -> None:
        self._dtr_state = False
        self._rts_state = False
        super().open()


def open_serial(port: str, baud: int) -> PassiveOpenSerial:
    """Open one exclusive, passive-control-line instance of the H1 transport."""
    return PassiveOpenSerial(port, baud, timeout=READ_TIMEOUT_S, dsrdtr=False,
                             rtscts=False, exclusive=True)


def crc32(data: bytes) -> int:
    return binascii.crc32(data) & 0xFFFFFFFF


def make_record(kind: int, sequence: int, timestamp: int, payload: bytes) -> bytes:
    header = SYNC + struct.pack("<HBBIIHB", len(payload) + TAIL_SIZE, kind, 0,
                                sequence, timestamp, len(payload), 0)
    return header + payload + struct.pack("<I", crc32(header + payload))


def read_records(source, now, deadline_s: float, on_log=None, on_quiet=None,
                 on_activity=None, allow_long_samples=False) -> Iterable[Tuple[bytes, bytes]]:
    """Yield validated records and retain log text separately from binary data.

    `on_activity(now())` marks newly received bytes. After a verified empty
    read, `on_quiet(now())` may return true to end a bounded command-response
    window; this never bypasses the deadline. A leftover partial record or
    split sync prefix at that point is a failure, not silently discarded text.
    The parser itself never sleeps or retries.
    """
    buffer = bytearray()

    def emit_log(part: bytes) -> None:
        if on_log:
            on_log(part)

    while True:
        while True:
            sync_at = buffer.find(SYNC)
            if sync_at < 0:
                # Preserve only a suffix that can begin a split binary sync.
                # Ordinary complete log text must not remain an error at timeout.
                keep = next((size for size in range(1, len(SYNC))
                             if buffer.endswith(SYNC[:size])), 0)
                length = len(buffer) - keep
                if length and on_log:
                    on_log(bytes(buffer[:length]))
                del buffer[:length]
                break
            if sync_at:
                if on_log:
                    on_log(bytes(buffer[:sync_at]))
                del buffer[:sync_at]
            if len(buffer) < HEADER_SIZE:
                # A pre-H1 printable banner is ordinary text, not binary sync.
                if buffer.startswith(b"YKH1 "):
                    newline = buffer.find(b"\n")
                    if newline < 0:
                        break
                    if on_log:
                        on_log(bytes(buffer[:newline + 1]))
                    del buffer[:newline + 1]
                    continue
                break
            record_len, kind, flags, _, _, payload_len, reserved = struct.unpack(
                "<HBBIIHB", buffer[4:HEADER_SIZE])
            if record_len != payload_len + TAIL_SIZE:
                raise RecordError("Length framing mismatch")
            if kind not in (SAMPLES, RESULT, TONE) or flags != 0 or reserved != 0:
                raise RecordError("Unsupported diagnostic record metadata")
            expected = {SAMPLES: RAW_BLOCK_BYTES, RESULT: 12, TONE: 64}[kind]
            long_ok = allow_long_samples and kind == SAMPLES and payload_len in (LONG_BLOCK_BYTES,
                                                                                 SEQUENCE_BLOCK_BYTES)
            if payload_len != expected and not long_ok:
                raise RecordError(f"Unexpected diagnostic payload: kind={kind} "
                                  f"payload={payload_len} expected={expected} "
                                  f"sequence={struct.unpack('<I', buffer[8:12])[0]}")
            if kind == RESULT:
                if len(buffer) < HEADER_SIZE + 4:
                    break
                if buffer[HEADER_SIZE + 1:HEADER_SIZE + 4] != b"\0\0\0":
                    raise RecordError("Nonzero terminal reserved bytes")
            total = HEADER_SIZE + payload_len + TAIL_SIZE
            if len(buffer) < total:
                break
            record = bytes(buffer[:total])
            expected_crc = struct.unpack("<I", record[-TAIL_SIZE:])[0]
            if crc32(record[:-TAIL_SIZE]) != expected_crc:
                raise RecordError("CRC mismatch")
            del buffer[:total]
            yield record[:HEADER_SIZE], record[HEADER_SIZE:-TAIL_SIZE]

        if now() >= deadline_s:
            if on_quiet is not None and not buffer and on_quiet(now()):
                return
            if buffer:
                raise RecordError("Incomplete or unverified serial data at timeout")
            return
        chunk = source.read(8192)
        if not chunk:
            if on_quiet is not None and on_quiet(now()):
                if buffer:
                    raise RecordError("Incomplete text or sync prefix after terminal response")
                return
            continue
        if on_activity is not None:
            on_activity(now())
        buffer.extend(chunk)


def complete_logs(raw: bytes, context: str) -> bytes:
    """Accept only complete, regulated ASCII log lines, ordered as received."""
    # Literal line ends, not splitlines(): VT/FF/NEL/etc. are invalid framing.
    position = 0
    for line in raw.splitlines(keepends=True):
        if not line.endswith(b"\n") or not line.startswith(b"LOG "):
            raise RecordError(f"Partial or invalid application log in {context}")
        line.decode("ascii")
        position += len(line)
    if position != len(raw):
        raise RecordError(f"Unterminated application log in {context}")
    return raw


def receive_response(source, command: bytes, timeout_s: float, now=time.monotonic,
                     quiet_s: float = TERMINAL_QUIET_S,
                     ) -> Tuple[List[Tuple[bytes, bytes]], bytes]:
    """Send one command and validate its entire bounded serial response.

    A terminal or fresh STATUS line starts a trailing quiet window; neither
    discards coalesced records nor permits truncated/corrupt trailing data.
    Any binary record after that response, or a second terminal, is an error.
    STATUS accepts no binary records. A read adapter supplies its actual empty
    read period; tests can therefore exercise real-time bounded termination.
    If the overall deadline intervenes, only a complete answer and its already
    validated trailing data are accepted; an empty response is always an error.
    """
    if not 0 < timeout_s <= 30 or not 0 < quiet_s <= 1:
        raise ValueError("Invalid response or quiet period")
    if command not in (b"STATUS", b"CAPTURE RAW", b"CAPTURE STREAM", b"SEQUENCE 0",
                       b"SEQUENCE 1", b"TONE 3", b"TONEOFF 3"):
        raise ValueError("Unsupported H1 command")
    entries: List[Tuple[bytes, bytes]] = []
    terminal: List[Optional[Tuple[bytes, bytes]]] = [None]
    status_seen = False
    quiet_started: Optional[float] = None
    startup = bytearray()
    response = bytearray()
    response_deadline: Optional[float] = None
    source.timeout = READ_TIMEOUT_S

    # Deliberately do not flush unknown input: buffered binary evidence or
    # partially received data is explicitly rejected and logged as a failure.
    for _ in read_records(source, now, now() + quiet_s, startup.extend):
        raise RecordError("Stale binary record received before command")
    complete_logs(bytes(startup), "startup")
    startup.clear()
    source.write(command + b"\r\n")
    source.flush()

    def activity(at: float) -> None:
        nonlocal quiet_started, response_deadline
        quiet_started = None
        if response_deadline is None:
            # A zero-duration ChunkFeed advances its own clock in read(). Get
            # the deadline after the first read, not before it can advance.
            # Real pyserial reads use the same actual arrival-time contract.
            response_deadline = at + timeout_s

    def quiet(at: float) -> bool:
        nonlocal quiet_started, status_seen, response_deadline
        if response_deadline is None:
            response_deadline = at + timeout_s
        # STATUS is text, not a binary record. Inspect already emitted complete
        # lines here without treating an incomplete text remainder as a reply.
        if command == b"STATUS":
            complete = bytes(response).split(b"\r\n")[:-1]
            status_seen = any(line.startswith(b"LOG STATUS ") for line in complete)
        if terminal[0] is None and not status_seen:
            return False
        if quiet_started is None:
            quiet_started = at
        return at - quiet_started >= quiet_s

    if response_deadline is None:
        response_deadline = now() + timeout_s
    for header, payload in read_records(source, now, response_deadline,
                                        response.extend, quiet, activity,
                                        allow_long_samples=command in (b"CAPTURE STREAM", b"SEQUENCE 0", b"SEQUENCE 1")):
        kind = header[6]
        if kind == RESULT:
            if command == b"STATUS":
                raise RecordError("Binary terminal in STATUS response")
            if terminal[0] is not None or status_seen:
                raise RecordError("Multiple terminal responses for one command")
            terminal[0] = (header, payload)
        elif terminal[0] is not None or status_seen or command == b"STATUS":
            raise RecordError("Unexpected binary record after command response")
        entries.append((header, payload))
    fresh_logs = complete_logs(bytes(response), "response")
    status_lines = [line for line in fresh_logs.splitlines()
                    if line.startswith(b"LOG STATUS ")]
    if command == b"STATUS":
        if len(status_lines) != 1:
            raise RecordError("Expected one fresh STATUS response")
        # Startup has already been drained; this status belongs to this command.
        return [], fresh_logs
    if terminal[0] is None:
        raise RecordError("No terminal result received")
    if status_lines:
        raise RecordError("STATUS text received for an audio command")
    return entries, fresh_logs


def response_status(logs: bytes) -> str:
    """Return one fresh status line; never accept an old or ambiguous status."""
    lines = logs.decode("ascii", "strict").splitlines()
    status_lines = [line for line in lines if line.startswith("LOG STATUS audio_ready=")]
    if len(status_lines) != 1:
        raise RecordError("Expected exactly one fresh STATUS line")
    fields = status_lines[0][len("LOG STATUS "):].split()
    expected = ("audio_ready", "tx_enabled", "free_heap", "largest_free")
    if len(fields) != len(expected):
        raise RecordError("Malformed STATUS fields")
    values = []
    for name, field in zip(expected, fields):
        key, separator, value = field.partition("=")
        if key != name or not separator or not value.isdigit():
            raise RecordError("Malformed STATUS fields")
        values.append(int(value))
    if values[0] not in (0, 1) or values[1] not in (0, 1) or any(value > 0xFFFFFFFF for value in values):
        raise RecordError("Out-of-range STATUS value")
    return status_lines[0][4:]


def words_s32(blocks: List[bytes]) -> List[int]:
    if any(len(block) % 4 for block in blocks):
        raise RecordError("Raw S32 slot data is not word aligned")
    words = [word for block in blocks
             for word in struct.unpack("<%dI" % (len(block) // 4), block)]
    return [word if word < 0x80000000 else word - 0x100000000 for word in words]


def word_stats(words: List[int]) -> Dict[str, object]:
    trailing: Counter = Counter()
    unsigned = [word & 0xFFFFFFFF for word in words]
    for word in unsigned:
        trailing_zeros = 32
        for bit in range(32):
            if word & (1 << bit):
                trailing_zeros = bit
                break
        trailing[trailing_zeros] += 1
    return {
        "word_count": len(words),
        "distinct_words": len(set(unsigned)),
        "signed_min": min(words),
        "signed_max": max(words),
        "negative_count": sum(value < 0 for value in words),
        "zero_fraction": sum(value == 0 for value in words) / len(words) if words else 1.0,
        "trailing_zero_histogram": {str(bit): count for bit, count in sorted(trailing.items())},
        "bit_alignment": "UNVERIFIED; do not infer a shift solely from zeros",
    }


def analyse_tone(record: bytes, amplifier_enabled: bool = True) -> Dict[str, object]:
    """Analyze 16 driver counters; no GPIO/DMA callback establishes acoustic proof.

    TX queue events additionally remain visible in raw-log diagnostics. The
    `amplifier_intentionally_enabled` JSON field describes only the requested command,
    never a measured active level or audible comparison.
    """
    if len(record) != 64:
        raise RecordError("Expected 64-byte playback counters")
    words = struct.unpack("<16I", record)
    expected_amp_calls = [1, 1, 0] if amplifier_enabled else [0, 0, 0]
    failed = []
    if words[0] != words[1] or not words[1]:
        failed.append("INCOMPLETE_WRITES")
    if words[2] != words[1] * RAW_BLOCK_BYTES:
        failed.append("ACCEPTED_BYTE_COUNT_MISMATCH")
    if list(words[3:6]) != expected_amp_calls:
        failed.append("AMPLIFIER_CLEANUP_OR_DURATION_CONTRACT")
    if any(words[index] != 0 for index in (6, 7, 8, 9, 10, 14, 15)):
        failed.append("DRIVER_OR_GPIO_ERROR")
    if words[11] != 3 or words[13] != 1:
        failed.append("FINAL_SILENCE_DRAIN_NOT_COMPLETE")
    if words[12] != 1:
        failed.append("LEAD_IN_TX_NOT_COMPLETE")
    return {
        "attempted_writes": words[0],
        "completed_writes": words[1],
        "bytes_accepted_by_driver": words[2],
        "amp_enable_count": words[3],
        "amp_disable_count": words[4],
        "amp_still_enabled": bool(words[5]),
        "rx_was_enabled_at_end": bool(words[6]),
        "tx_driver_message_queue_overflow_events": words[7],
        "physical_dma_underrun_measured": False,
        "write_failures": words[8],
        "preload_error": words[9],
        "last_write_error": words[10],
        "final_silence_driver_observation_count": words[11],
        "lead_in_tx_complete": bool(words[12]),
        "final_silence_drain_complete": bool(words[13]),
        "dma_tail_drain_error": words[14],
        "amp_gpio_error_status": words[15],
        "driver_observed_events_not_electrical_or_acoustic_proof": True,
        "software_failures": failed,
        "amplifier_intentionally_enabled": amplifier_enabled,
        "software_pass": not failed,
        "physical_sound_measured": False,
        "voltage_measured": False,
        "note": "Driver/GPIO/DMA counters are not audible, BTL-safety or electrical measurements.",
    }


def analyse_capture(blocks: List[bytes], timestamps: List[int]) -> Dict[str, object]:
    if not blocks or any(len(block) != RAW_BLOCK_BYTES for block in blocks):
        raise RecordError("Incomplete or incompatible raw blocks")
    if len(blocks) != len(timestamps):
        raise RecordError("Raw blocks and timestamps do not correspond")
    all_words = words_s32(blocks)
    left = all_words[0::2]
    right = all_words[1::2]
    clipped = sum(abs(value) > 0x7FFFFF00 for value in all_words)
    gaps = [(b - a) & 0xFFFFFFFF for a, b in zip(timestamps, timestamps[1:])]
    return {
        "result": "RECORD_INTEGRITY_PASSED; MICROPHONE_PHYSICAL_VALIDATION_REQUIRED",
        "captured_blocks": len(blocks),
        "captured_frames_per_slot": len(blocks) * 480,
        "acquisition_window_s": len(blocks) * 0.010,
        "capture_before_uart_transfer": True,
        "sustained_audio_streaming_claim": False,
        "sample_timestamp_gaps_ms_wrapped": gaps,
        "timestamp_sequence_non_backwards_modulo_u32": all(gap < 0x80000000 for gap in gaps),
        "timestamp_from_read_return": True,
        "timestamp_from_hardware_dma_event": False,
        "timestamp_uint32_wrap_ms": 0x100000000,
        "device_timestamp_not_i2s_clock_measurement": True,
        "clock_frequency_measured": False,
        "independent_dma_continuity_measured": False,
        "near_full_scale_word_fraction": clipped / len(all_words),
        "mean_fraction_of_full_scale": sum(all_words) / len(all_words) / 2147483648.0,
        "rms_fraction_of_full_scale": math.sqrt(sum(float(value) ** 2 for value in all_words) /
                                                 len(all_words)) / 2147483648.0,
        "slot_0": word_stats(left),
        "slot_1": word_stats(right),
        "all_slot_words_note": "Do not average slots or apply a bit shift as calibrated processing.",
        "physical_slot_mapping": "OPERATOR_DECLARED: slot0=right, slot1=left (working convention)",
         "microphone_slot_mapping_record": "hardware/microphone-slot-mapping.md",
         "independent_acoustic_mapping_measurement": "NOT_VERIFIED_BY_ARCHIVED_CAPTURE",
        "real_stimulus_verified": False,
    }


def analyse_sequence(raw: bytes, slot: int) -> Dict[str, object]:
    """Measure one selected slot from the retained simultaneous stereo image."""
    if len(raw) != SEQUENCE_BLOCK_COUNT * SEQUENCE_BLOCK_BYTES or slot not in (0, 1):
        raise RecordError("Invalid sequence sample buffer or digital slot")
    values = struct.unpack(f"<{len(raw) // 2}h", raw)[slot::2]
    centred = [float(value) - sum(values) / len(values) for value in values]
    rms = math.sqrt(sum(value * value for value in centred) / len(values))
    peak = max(abs(value) for value in centred)
    return {"selected_digital_slot": slot,
            "representation": "selected slot from simultaneous every-sixth-frame S16 after raw slot >>16; 8 kHz mono derivation",
            "sample_count": len(values),
            "raw_rms_s16": math.sqrt(sum(float(value) ** 2 for value in values) / len(values)),
            "centred_rms_s16": rms,
            "centred_peak_s16": peak,
            "centred_rms_dbfs_s16": 20.0 * math.log10(rms / 32768.0) if rms else None,
            "centred_peak_dbfs_s16": 20.0 * math.log10(peak / 32768.0) if peak else None,
            "calibrated_spl": False, "bit_alignment_verified": False,
            "slot_interpretation": f"operator-declared {'right' if slot == 0 else 'left'} microphone",
            "physical_microphone_mapping": "operator-declared working convention, not an archived acoustic proof",
            "interpretation": "Relative retained-payload level statistic only. It does not prove intelligibility, calibrated SPL or raw S32 PCM alignment."}


def analyse_simultaneous_slots(raw: bytes) -> Dict[str, object]:
    """Compare per-slot retained levels from a simultaneous diagnostic capture."""
    if len(raw) != LONG_BLOCK_COUNT * LONG_BLOCK_BYTES:
        raise RecordError("Invalid simultaneous stereo diagnostic payload length")
    values = struct.unpack(f"<{len(raw) // 2}h", raw)
    statistics = {}
    for slot in (0, 1):
        channel = values[slot::2]
        mean = sum(channel) / len(channel)
        centred = [float(value) - mean for value in channel]
        rms = math.sqrt(sum(value * value for value in centred) / len(channel))
        peak = max(abs(value) for value in centred)
        statistics[f"slot_{slot}"] = {
            "raw_rms_s16": math.sqrt(sum(float(value) ** 2 for value in channel) / len(channel)),
            "centred_rms_s16": rms,
            "centred_peak_s16": peak,
            "centred_rms_dbfs_s16": 20.0 * math.log10(rms / 32768.0) if rms else None,
            "centred_peak_dbfs_s16": 20.0 * math.log10(peak / 32768.0) if peak else None}
    first = statistics["slot_0"]["centred_rms_s16"]
    second = statistics["slot_1"]["centred_rms_s16"]
    return {"representation": "simultaneous every-third-frame S16 after raw slot >>16; 16 kHz stereo",
            "frames_per_slot": LONG_BLOCK_COUNT * LONG_BLOCK_BYTES // 4,
            "by_slot": statistics,
            "slot1_minus_slot0_centred_rms_db": (20.0 * math.log10(second / first)
                                                 if first > 0 and second > 0 else None),
            "larger_retained_level_slot": 0 if first > second else 1 if second > first else None,
            "calibrated_spl": False, "bit_alignment_verified": False,
            "physical_microphone_mapping_verified": False,
            "physical_mapping_requires_reversed_stimulus_control": True,
            "interpretation": "Same-utterance relative retained-payload levels only. No mic identity, intelligibility, calibrated SPL or raw S32 alignment is established."}


def write_capture_files(output: Path, blocks: List[bytes]) -> None:
    raw = b"".join(blocks)
    (output / "capture_s32le_stereo_48khz.raw").write_bytes(raw)
    with wave.open(str(output / "capture_s32le_stereo_48khz.wav"), "wb") as wav:
        wav.setnchannels(2)
        wav.setsampwidth(4)
        wav.setframerate(48000)
        wav.writeframes(raw)


def receive_serial(port: str, baud: int, timeout: float, command: bytes,
                   quiet_boot_s: float = TERMINAL_QUIET_S,
                   ) -> Tuple[List[Tuple[bytes, bytes]], bytes, bytes]:
    """Collect one real command without early-return loss or hardware claims."""
    if quiet_boot_s != TERMINAL_QUIET_S:
        raise ValueError("H1 uses the same bounded startup validation window")
    with open_serial(port, baud) as ser:
        entries, logs = receive_response(ser, command, timeout)
    return entries, logs, b""


def serial_status(port: str, baud: int, timeout: float = 3) -> str:
    """Read existing port metadata; this command never resets or flashes a device."""
    _, logs, _ = receive_serial(port, baud, timeout, b"STATUS")
    return logs.decode("utf-8", errors="backslashreplace")


def finish_report(output: Path, mode: str, report: Dict[str, object]) -> int:
    report.setdefault("evidence_class", "SERIAL-HIL")
    report["physical_audio_verified"] = False
    report["electrical_measurements_performed"] = False
    report.setdefault("finished_utc", datetime.now(timezone.utc).isoformat())
    output.mkdir(parents=True, exist_ok=True)
    if mode == "status":
        report["result"] = "OBSERVED" if report.get("status_observed") else "FAIL"
    else:
        report["result"] = "PASS" if report.get("software_pass" if mode in
                                            ("tone", "toneoff", "sequence0", "sequence1")
                                            else "record_sequence_valid") else "FAIL"
    (output / "report.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n",
                                         encoding="utf-8")
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return 0 if report["result"] in ("PASS", "OBSERVED") else 2


def collect(args: argparse.Namespace) -> int:
    report: Dict[str, object] = {
        "schema": "yankivo-h1-serial-observation-v3",
        "source": getattr(args, "source", "REAL_SERIAL"),
        "evidence_class": getattr(args, "evidence_class", "SERIAL-HIL"),
        "started_utc": datetime.now(timezone.utc).isoformat(),
        "port": args.port,
        "command": args.mode,
        "expected_raw_blocks": RAW_BLOCK_COUNT if args.mode == "raw" else None,
        "expected_long_blocks": LONG_BLOCK_COUNT if args.mode == "long" else None,
        "firmware_build_hash": args.firmware_hash,
    }
    output: Path = args.output
    output.mkdir(parents=True, exist_ok=True)
    try:
        requested = {"raw": b"CAPTURE RAW", "long": b"CAPTURE STREAM",
                     "sequence0": b"SEQUENCE 0", "sequence1": b"SEQUENCE 1",
                     "tone": b"TONE 3", "toneoff": b"TONEOFF 3",
                     "status": b"STATUS"}[args.mode]
        entries, logs, startup_logs = receive_serial(args.port, args.baud, args.timeout, requested)
        (output / "serial.log").write_bytes(logs)
        (output / "startup-serial.log").write_bytes(startup_logs)
        samples: List[Tuple[int, int, bytes]] = []
        tones: List[Dict[str, object]] = []
        terminal: Optional[Dict[str, object]] = None
        for header, payload in entries:
            kind = header[6]
            _, _, _, _, sequence, timestamp, _, _ = struct.unpack(HEADER_FORMAT, header)
            if kind == SAMPLES:
                samples.append((sequence, timestamp, payload))
            elif kind == TONE:
                tones.append(analyse_tone(payload, amplifier_enabled=args.mode != "toneoff"))
            else:
                outcome, value, error = struct.unpack("<B3xII", payload)
                if payload[1:4] != b"\0\0\0":
                    raise RecordError("Nonzero terminal reserved bytes")
                if terminal is not None:
                    raise RecordError("Multiple terminal responses for one command")
                terminal = {"sequence": sequence, "outcome": outcome,
                            "value": value, "esp_error": error}
        if args.mode == "status":
            report["observed_status"] = response_status(logs)
            report["status_observed"] = True
            return finish_report(output, args.mode, report)
        report["terminal"] = terminal
        report["record_count"] = len(entries)
        report["tone"] = tones[-1] if tones else None
        if args.mode in ("sequence0", "sequence1"):
            import re
            report["software_pass"] = bool(terminal and terminal["outcome"] == SEQUENCE_DONE and
                                           terminal["sequence"] == int(args.mode[-1]) and
                                           terminal["value"] == SEQUENCE_BLOCK_COUNT and
                                           terminal["esp_error"] == 0 and len(tones) == 1 and
                                           tones[0]["software_pass"])
            if not report["software_pass"]:
                raise RecordError("Sequence terminal/tone contract did not complete successfully")
            if len(samples) != SEQUENCE_BLOCK_COUNT or any(
                    len(entry[2]) != SEQUENCE_BLOCK_BYTES for entry in samples):
                raise RecordError("Sequence record count or stereo 8 kHz payload length is wrong")
            if [entry[0] for entry in samples] != list(range(SEQUENCE_BLOCK_COUNT)):
                raise RecordError("Sequence record order, duplication or missing block")
            lines = logs.splitlines()
            speech = [line for line in lines if line.startswith(
                b"LOG H1-SEQ: tone done; speak now for five seconds")]
            replay = [line for line in lines if line.startswith(
                b"LOG H1-SEQ: capture done; record=5s; replay begins now")]
            end = [line for line in lines if line.startswith(b"LOG H1-SEQ: end ")]
            if len(speech) != 1 or len(replay) != 1 or len(end) != 1:
                raise RecordError("Sequence phase log is missing or ambiguous")
            try:
                fields = {part.split(b"=", 1)[0].decode("ascii"):
                          int(part.split(b"=", 1)[1])
                          for part in end[0].split()[2:] if b"=" in part}
            except (UnicodeDecodeError, ValueError, IndexError) as error:
                raise RecordError("Malformed sequence phase counters") from error
            expected_fields = {"captured": 500, "samples": 40000,
                               "replay": 500, "rx_qovf": 0, "tx_active_qovf": 0,
                               "amp_after": 1, "err": 0}
            if any(fields.get(key) != value for key, value in expected_fields.items()) or not (
                    4950 <= fields.get("capture_ms", 0) <= 5150):
                raise RecordError("Sequence phase counters violate the bounded software contract")
            raw = b"".join(entry[2] for entry in samples)
            slot = int(args.mode[-1])
            file_label = f"sequence_slot{slot}_unfiltered_mono_s16le_8khz"
            stereo_label = "sequence_simultaneous_stereo_s16le_8khz"
            mono = b"".join(raw[index:index + 2] for index in range(2 * slot, len(raw), 4))
            (output / (file_label + ".raw")).write_bytes(mono)
            (output / (stereo_label + ".raw")).write_bytes(raw)
            with wave.open(str(output / (stereo_label + ".wav")), "wb") as wav:
                wav.setnchannels(2)
                wav.setsampwidth(2)
                wav.setframerate(SEQUENCE_RATE)
                wav.writeframes(raw)
            with wave.open(str(output / (file_label + ".wav")), "wb") as wav:
                wav.setnchannels(1)
                wav.setsampwidth(2)
                wav.setframerate(SEQUENCE_RATE)
                wav.writeframes(mono)
            report.update({"sequence_counters": fields,
                           "selected_digital_slot": slot,
                           "sequence_artifact_basename": file_label,
                           "simultaneous_stereo_artifact_basename": stereo_label,
                           "retained_payload_level_statistics": analyse_sequence(raw, slot),
                           "tone_control_report": tones[0],
                           "nominal_tone_s": 1.0, "nominal_capture_s": 5.0,
                           "nominal_replay_s": 5.0, "live_echo": False,
                           "capture_rate_hz": SEQUENCE_RATE, "capture_channels": 2,
                           "derivation": "both neutral I2S slots captured concurrently; every sixth literal S32 stereo frame >>16; 8 kHz interleaved S16LE; selected slot replayed as S16<<16 on both physical speaker channels with sixfold repetition",
                           "bit_alignment_verified": False,
                           "physical_microphone_verified": False,
                           "note": "Transport/software contract only; tone audibility, speech recording and replay audibility require separate operator observations."})
        elif args.mode in ("tone", "toneoff"):
            if len(tones) != 1:
                raise RecordError("Expected exactly one tone report")
            report["software_pass"] = bool(tones[-1]["software_pass"] and terminal and
                                           terminal["outcome"] == TONE_DONE and
                                           terminal["esp_error"] == 0 and
                                           terminal["value"] == 1)
        elif args.mode == "long":
            if not terminal or terminal["outcome"] != LONG_DONE:
                raise RecordError("Long-capture terminal outcome is missing or wrong")
            if terminal["sequence"] != LONG_BLOCK_COUNT:
                raise RecordError("Terminal does not declare the fixed long-capture count")
            if terminal["esp_error"] != 0:
                raise RecordError("Long capture returned an explicit ESP-IDF/device error")
            if terminal["value"] != len(samples) or len(samples) != LONG_BLOCK_COUNT:
                raise RecordError("Expected long records matching the terminal count")
            if any(len(entry[2]) != LONG_BLOCK_BYTES for entry in samples):
                raise RecordError("Incorrect unfiltered 16 kHz stereo S16 payload length")
            report["record_sequence_valid"] = [entry[0] for entry in samples] == list(range(LONG_BLOCK_COUNT))
            if not report["record_sequence_valid"]:
                raise RecordError("Missing, duplicate or out-of-order long record")
            import re
            count = f"{LONG_BLOCK_COUNT}".encode("ascii")
            match = re.fullmatch(rb"LOG H1-SPEAK: bounded one-second stereo capture begins now\r\n"
                                 rb"LOG H1-LONG: acquired=" + count + rb" sent=" + count +
                                 rb" rx_qovf=0 capture_ms=([0-9]+) err=0", logs.strip())
            if not match:
                raise RecordError("Long capture timing/RX-overflow report is missing or unhealthy")
            report["observed_capture_duration_ms"] = int(match[1])
            report["nominal_duration_matches_observation"] = 950 <= int(match[1]) <= 1100
            raw = b"".join(entry[2] for entry in samples)
            (output / "capture_unfiltered_every3_stereo_s16le_16khz.raw").write_bytes(raw)
            with wave.open(str(output / "capture_unfiltered_every3_stereo_s16le_16khz.wav"), "wb") as wav:
                wav.setnchannels(2)
                wav.setsampwidth(2)
                wav.setframerate(16000)
                wav.writeframes(raw)
            report.update({"captured_frames_per_slot": LONG_BLOCK_COUNT * 160,
                           "input_frames_per_slot_observed": LONG_BLOCK_COUNT * 480,
                           "nominal_capture_s": 1.0,
                           "derivation": "every third literal S32 slot frame >>16; unfiltered S16 diagnostic view",
                           "lower_24_bits_retained": False,
                           "other_slot_retained": True,
                           "simultaneous_slot_level_statistics": analyse_simultaneous_slots(raw),
                           "timestamps_are_acquisition_boundaries": False,
                           "transfer_is_after_capture": False,
                           "transfer_during_bounded_capture": True,
                           "lower_bits_retained": "none (>>16)",
                           "bit_alignment_verified": False,
                           "physical_microphone_verified": False})
        else:
            if not terminal or terminal["outcome"] != CAPTURE_DONE:
                raise RecordError("Capture terminal outcome is missing or wrong")
            if terminal["sequence"] != RAW_BLOCK_COUNT:
                raise RecordError("Terminal result does not declare 10-block capture")
            if terminal["esp_error"] != 0:
                raise RecordError("Capture command returned ESP-IDF error")
            if terminal["value"] != len(samples) or len(samples) != RAW_BLOCK_COUNT:
                raise RecordError("Expected 10 raw records matching the terminal count")
            report["record_sequence_valid"] = [entry[0] for entry in samples] == list(range(10))
            if not report["record_sequence_valid"]:
                raise RecordError("Missing, duplicate or out-of-order raw block")
            report.update(analyse_capture([entry[2] for entry in samples],
                                          [entry[1] for entry in samples]))
            write_capture_files(output, [entry[2] for entry in samples])
        return finish_report(output, args.mode, report)
    except Exception as error:
        report["failure_reason"] = str(error)
        if args.mode in ("tone", "toneoff", "sequence0", "sequence1"):
            report["software_pass"] = False
        else:
            report["record_sequence_valid"] = False
        return finish_report(output, args.mode, report)


class FakeSerial:
    """Deterministic serial adapter; every empty request represents 20 ms."""

    def __init__(self, startup: List[bytes], responses: List[bytes]):
        self.startup = startup
        self.responses = responses
        self.startup_done = not startup
        self.writes: List[bytes] = []
        self.empty_reads = 0
        self.quiet_reads_after_terminal = 0
        self.timeout = READ_TIMEOUT_S
        self.clock = 0.0

    def now(self) -> float:
        return self.clock

    def read(self, _size: int) -> bytes:
        chunks = self.responses if self.startup_done else self.startup
        self.clock += READ_TIMEOUT_S
        return chunks.pop(0) if chunks else b""

    def write(self, data: bytes) -> int:
        if self.writes:
            raise AssertionError("FakeSerial accepts only one command")
        self.startup_done = True
        _len = len(data)
        self.writes.append(data)
        return _len

    def flush(self) -> None:
        self.flushed = True

    def __enter__(self):
        return self

    def __exit__(self, *_exception) -> None:
        return None


def _expect_response_rejected(command: bytes, data: bytes) -> None:
    source = FakeSerial([b""], [data])
    try:
        receive_response(source, command, 0.5, source.now)
    except RecordError:
        return
    raise AssertionError(f"Trailing/incomplete serial response accepted for {command!r}")


def _self_test_collector(sample: bytes, terminal: bytes) -> None:
    good = b"LOG start\r\n" + sample + b"LOG transferred\r\n" + terminal
    split = len(good) - len(terminal) - 3
    source = FakeSerial([b""], [good[:13], b"", b"", good[13:47], b"", b"",
                                      good[47:split], good[split:]])
    entries, logs = receive_response(source, b"CAPTURE RAW", 1, source.now)
    assert len(entries) == 11 and entries[-1][0][6] == RESULT
    assert logs == b"LOG start\r\nLOG transferred\r\n"
    assert source.writes == [b"CAPTURE RAW\r\n"] and source.flushed
    assert source.clock < 1

    status = b"LOG STATUS audio_ready=1 tx_enabled=0 free_heap=223800 largest_free=110592\r\n"
    source = FakeSerial([b"LOG old startup\r\n", b""], [status[:18], status[18:], b""])
    entries, logs = receive_response(source, b"STATUS", 1, source.now)
    assert not entries
    assert response_status(logs).startswith("STATUS audio_ready=1 tx_enabled=0")
    assert source.clock < 0.3
    for suffix in (terminal, terminal[:-1], sample, b"YKH", b"LOG incomplete",
                   b"garbage\r\n", b"\xffLOG bad\r\n"):
        _expect_response_rejected(b"CAPTURE RAW", b"LOG start\r\n" + terminal + suffix)
    _expect_response_rejected(b"STATUS", terminal)
    _expect_response_rejected(b"STATUS", status + status)
    invalid_status = b"LOG STATUS audio_ready=2 tx_enabled=0 free_heap=223800 largest_free=110592\r\n"
    source = FakeSerial([b""], [invalid_status])
    _, status_logs = receive_response(source, b"STATUS", 0.5, source.now)
    try:
        response_status(status_logs)
    except RecordError:
        pass
    else:
        raise AssertionError("Invalid STATUS field values were accepted")
    _expect_response_rejected(b"CAPTURE RAW", b"")
    failed = make_record(RESULT, RAW_BLOCK_COUNT, 1,
                         struct.pack("<B3xII", CAPTURE_DONE, 0, 263))
    source = FakeSerial([b""], [b"LOG captured\r\n" + failed])
    entries, _ = receive_response(source, b"CAPTURE RAW", 0.5, source.now)
    assert len(entries) == 1 and struct.unpack("<I", entries[0][1][8:])[0] == 263
    corrupt = bytearray(terminal)
    corrupt[-1] ^= 1
    _expect_response_rejected(b"CAPTURE RAW", terminal + bytes(corrupt))
    _expect_response_rejected(b"CAPTURE RAW", terminal + b"YKH")
    _expect_response_rejected(b"CAPTURE RAW", terminal + b"LOG incomplete")
    source = FakeSerial([terminal], [terminal])
    try:
        receive_response(source, b"CAPTURE RAW", 0.5, source.now)
    except RecordError:
        pass
    else:
        raise AssertionError("A stale binary record was accepted")


def _reject_record(record: bytes) -> None:
    try:
        list(read_records(ChunkFeed([record]), time.monotonic, time.monotonic() + 1))
    except RecordError:
        return
    raise AssertionError("Diagnostic corruption or reserved metadata was accepted")


def _self_test_nonzero_terminal_collection(sample: bytes) -> None:
    """A valid-but-failed device operation must be a failed collection report."""
    import tempfile

    terminal = make_record(RESULT, RAW_BLOCK_COUNT, 1,
                           struct.pack("<B3xII", CAPTURE_DONE, 1, 263))
    original_open = globals()["open_serial"]
    source = FakeSerial([b""], [sample + terminal])
    try:
        globals()["open_serial"] = lambda port, baud: source
        args = argparse.Namespace(port="FAKE", baud=1500000, mode="raw", timeout=1,
                                  output=None, firmware_hash="SYNTHETIC",
                                  source="SYNTHETIC", evidence_class="SYNTHETIC-UNIT")
        with tempfile.TemporaryDirectory() as directory:
            args.output = Path(directory)
            assert collect(args) == 2
            report = json.loads((args.output / "report.json").read_text(encoding="utf-8"))
            assert report["result"] == "FAIL"
            assert report["source"] == "SYNTHETIC"
            assert report["evidence_class"] == "SYNTHETIC-UNIT"
            assert report["terminal"]["esp_error"] == 263
            assert report["failure_reason"] == "Capture command returned ESP-IDF error"
            assert not list(args.output.glob("*.wav"))
    finally:
        globals()["open_serial"] = original_open


def self_test() -> int:
    payload = b"".join(struct.pack("<II", index, 0xffffffff - index) for index in range(480))
    assert len(payload) == RAW_BLOCK_BYTES
    record = make_record(SAMPLES, 0, 1234, payload)
    partitions = [record[:1], record[1:4], record[4:18], record[18:39], record[39:1000],
                  record[1000:2500], record[2500:]]
    chunks: List[bytes] = [b"LOG YKH1 text is not a binary sync\r\n"]
    for part in partitions:
        chunks.extend([part[:2], b"", part[2:]])
    parsed = list(read_records(ChunkFeed(chunks), time.monotonic, time.monotonic() + 1))
    assert len(parsed) == 1 and parsed[0][1] == payload
    terminal_record = make_record(RESULT, RAW_BLOCK_COUNT, 1300,
                                 struct.pack("<B3xII", CAPTURE_DONE, 1, 0))
    paired = record + terminal_record
    parsed = list(read_records(ChunkFeed([paired]), time.monotonic, time.monotonic() + 1))
    assert len(parsed) == 2
    samples = [make_record(SAMPLES, index, 1234 + index * 10, payload)
               for index in range(RAW_BLOCK_COUNT)]
    _self_test_collector(b"".join(samples), terminal_record)
    _self_test_nonzero_terminal_collection(record)
    long_payload = bytes(2 * index % 256 for index in range(LONG_BLOCK_BYTES))
    long_records = b"".join(make_record(SAMPLES, index, 5000 + index, long_payload)
                           for index in range(LONG_BLOCK_COUNT))
    long_end = make_record(RESULT, LONG_BLOCK_COUNT, 9000,
                           struct.pack("<B3xII", LONG_DONE, LONG_BLOCK_COUNT, 0))
    long_log = (b"LOG H1-SPEAK: bounded one-second stereo capture begins now\r\n"
                b"LOG H1-LONG: acquired=100 sent=100 rx_qovf=0 "
                b"capture_ms=1000 err=0\r\n")
    source = FakeSerial([b""], [long_records + long_log + long_end])
    entries, logs = receive_response(source, b"CAPTURE STREAM", 15, source.now)
    assert len(entries) == LONG_BLOCK_COUNT + 1 and logs == long_log
    assert entries[-1][0][6] == RESULT and entries[-1][0][7] == 0
    corrupt = bytearray(record)
    corrupt[-1] ^= 1
    _reject_record(bytes(corrupt))
    reserved = bytearray(record)
    reserved[18] = 1
    _reject_record(bytes(reserved))
    _reject_record(make_record(RESULT, RAW_BLOCK_COUNT, 1,
                               b"\x01\x00\x00\x01" + struct.pack("<II", 1, 0)))
    chunks = [b"ordinary text with no sync\r\n"]
    logs = bytearray()
    assert not list(read_records(ChunkFeed(chunks), time.monotonic,
                                 time.monotonic() + 1, logs.extend))
    assert bytes(logs) == chunks[0]
    for prefix in (b"Y", b"YK", b"YKH"):
        _reject_record(prefix)
    _reject_record(record[:-1])
    stats = analyse_capture([payload] * 10, [0xFFFFFFF6] + [6 + 10 * i for i in range(9)])
    assert stats["captured_frames_per_slot"] == 4800
    assert stats["acquisition_window_s"] == 0.1
    assert stats["sample_timestamp_gaps_ms_wrapped"][0] == 16
    assert stats["timestamp_sequence_non_backwards_modulo_u32"]
    dangerous = [100, 100, 384000, 1, 0, 1, 0, 0, 0, 0, 0, 3, 0, 1, 0, 0]
    assert not analyse_tone(struct.pack("<16I", *dangerous))["software_pass"]
    good = list(dangerous)
    good[4], good[5], good[12] = 1, 0, 1
    assert analyse_tone(struct.pack("<16I", *good))["software_pass"]
    for index in (2, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15):
        bad = list(good)
        bad[index] = 0 if index in (11, 12, 13) else 1
        assert not analyse_tone(struct.pack("<16I", *bad))["software_pass"]
    for index, value in ((5, 1), (11, 4), (12, 2), (13, 2)):
        bad = list(good)
        bad[index] = value
        assert not analyse_tone(struct.pack("<16I", *bad))["software_pass"]
    disabled = list(good)
    disabled[3:5] = [0, 0]
    assert analyse_tone(struct.pack("<16I", *disabled), amplifier_enabled=False)["software_pass"]
    for index in (3, 4):
        bad = list(disabled)
        bad[index] = 1
        assert not analyse_tone(struct.pack("<16I", *bad), amplifier_enabled=False)["software_pass"]
    with tempfile.TemporaryDirectory() as directory:
        tone_wire = make_record(TONE, 0, 100, struct.pack("<16I", *good))
        sequence_blocks = b"".join(make_record(SAMPLES, index, 200 + index,
                                               struct.pack("<160h", *range(160)))
                                   for index in range(SEQUENCE_BLOCK_COUNT))
        sequence_log = (
            b"LOG H1-SEQ: 1 kHz tone 1 s, then 5 s simultaneous stereo slot capture with amplifier OFF, then one 5 s selected-slot replay\r\n"
            b"LOG H1-SEQ: tone done; speak now for five seconds\r\n"
            b"LOG H1-SEQ: capture done; record=5s; replay begins now\r\n"
            b"LOG H1-SEQ: end captured=500 samples=40000 capture_ms=5000 "
            b"replay=500 rx_qovf=0 tx_active_qovf=0 amp_after=1 err=0\r\n")
        sequence_end = make_record(RESULT, 0, 2000,
                                   struct.pack("<B3xII", SEQUENCE_DONE, SEQUENCE_BLOCK_COUNT, 0))
        source = FakeSerial([b""], [tone_wire + sequence_blocks + sequence_log + sequence_end])
        original_open = globals()["open_serial"]
        try:
            globals()["open_serial"] = lambda port, baud: source
            args = argparse.Namespace(port="FAKE", baud=1500000, mode="sequence0", timeout=15,
                                      output=Path(directory), firmware_hash="SYNTHETIC",
                                      source="SYNTHETIC", evidence_class="SYNTHETIC-UNIT")
            assert collect(args) == 0
            sequence_report = json.loads((args.output / "report.json").read_text(encoding="utf-8"))
            assert sequence_report["result"] == "PASS"
            assert sequence_report["nominal_capture_s"] == 5.0
            assert sequence_report["selected_digital_slot"] == 0
            assert sequence_report["capture_channels"] == 2
            with wave.open(str(args.output / "sequence_slot0_unfiltered_mono_s16le_8khz.wav"), "rb") as wav:
                assert (wav.getframerate(), wav.getnframes(), wav.getnchannels(), wav.getsampwidth()) == (8000, 40000, 1, 2)
            with wave.open(str(args.output / "sequence_simultaneous_stereo_s16le_8khz.wav"), "rb") as wav:
                assert (wav.getframerate(), wav.getnframes(), wav.getnchannels(), wav.getsampwidth()) == (8000, 40000, 2, 2)
            assert (args.output / "sequence_slot0_unfiltered_mono_s16le_8khz.raw").stat().st_size == 80000
            assert (args.output / "sequence_simultaneous_stereo_s16le_8khz.raw").stat().st_size == 160000
            sequence_end_slot1 = make_record(
                RESULT, 1, 2000, struct.pack("<B3xII", SEQUENCE_DONE,
                                             SEQUENCE_BLOCK_COUNT, 0))
            globals()["open_serial"] = lambda port, baud: FakeSerial(
                [b""], [tone_wire + sequence_blocks + sequence_log + sequence_end_slot1])
            args.mode = "sequence1"
            args.output = Path(directory) / "slot1"
            assert collect(args) == 0
            with wave.open(str(args.output / "sequence_slot1_unfiltered_mono_s16le_8khz.wav"), "rb") as wav:
                assert (wav.getframerate(), wav.getnframes(), wav.getnchannels(), wav.getsampwidth()) == (8000, 40000, 1, 2)
            assert not (args.output / "sequence_slot0_unfiltered_mono_s16le_8khz.wav").exists()
            assert json.loads((args.output / "report.json").read_text(
                encoding="utf-8"))["terminal"]["sequence"] == 1
            args.mode = "sequence0"
            for index, (damaged, replacement) in enumerate(((b"captured=500", b"captured=499"),
                                                           (b"rx_qovf=0", b"rx_qovf=1"),
                                                           (b"amp_after=1", b"amp_after=0"))):
                bad_source = FakeSerial([b""], [(tone_wire + sequence_blocks + sequence_log +
                                                 sequence_end).replace(damaged, replacement)])
                globals()["open_serial"] = lambda port, baud: bad_source
                args.output = Path(directory) / ("bad" + str(index))
                assert collect(args) == 2
                rejected = json.loads((args.output / "report.json").read_text(encoding="utf-8"))
                assert rejected["software_pass"] is False
        finally:
            globals()["open_serial"] = original_open
    print(json.dumps({"source": "SYNTHETIC", "result": "PASS",
                      "real_hardware_verified": False,
                      "tests": ["fragmented and coalesced binary records",
                                "printable YKH1 log", "CRC/metadata/reserved rejection",
                                "incomplete record rejection", "bounded trailing quiet window",
                                "trailing, duplicate, and corrupt record rejection",
                                "fresh and well-formed STATUS only", "uint32 timestamp wrap",
                                "100 ms statistics contract", "unsafe amplifier state rejection",
                                "lead-in and three-final-silence observations",
                                "mandatory tone error fields",
                                "sequence success plus counter-failure rejection",
                                 "slot-specific sequence artifact naming"]}, indent=2))
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM7")
    parser.add_argument("--baud", type=int, default=1500000)
    parser.add_argument("--timeout", type=float, default=15)
    parser.add_argument("--mode", choices=["raw", "long", "sequence0", "sequence1", "tone", "toneoff", "status"], default="raw")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--firmware-hash")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    if args.output is None or not args.firmware_hash:
        parser.error("real serial observations require --output and a firmware artifact hash")
    if not (0 < args.timeout <= 30 and args.baud == 1500000):
        parser.error("only the bounded H1 transport is supported")
    return collect(args)


if __name__ == "__main__":
    sys.exit(main())
