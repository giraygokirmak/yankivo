# H1 USB-UART diagnostic protocol

**Scope:** development instrumentation only. It is not a Yankivo product network protocol, a backend,
or proof of electrical safety. No host/self test may be reported as a hardware result.

## Format

Asynchronous 8-N-1 at **1,500,000 baud**. Regulated application text begins with `LOG `; ROM
bootloader output is outside application control. Binary records start with `59 4b 48 01`, never
with a printable `YKH1` sentinel.

| Field | Size | Encoding | Meaning |
| --- | ---: | --- | --- |
| `sync` | 4 | `59 4b 48 01` | Binary version 1 |
| `record_length` | 2 | little-endian uint16 | Payload size plus four-byte CRC |
| `record_type` | 1 | uint8 | 1: raw capture, 2: terminal result, 3: tone counters |
| `flags` | 1 | 0 | No extension flags |
| `sequence` | 4 | little-endian uint32 | Capture block from 0, or expected capture count |
| `device_timestamp_ms` | 4 | little-endian uint32 | Capture read completion for sample records; current device time otherwise |
| `payload_length` | 2 | little-endian uint16 | 3,840 for raw, 64 for counters, 12 for terminal |
| `reserved` | 1 | 0 | Must be zero |
| `payload` | variable | below | Data |
| `crc32` | 4 | little-endian uint32 | IEEE 802.3 CRC-32 over header and payload |

The host keeps partial records across reads, rejects CRC/metadata errors, checks complete ordered
sample sequences, and retains printable log text separately. Any data that does not validate is
not silently promoted to a successful capture. Incomplete binary data or a sync prefix remaining
at the local deadline raises `RecordError`; an absent terminal response is also a failure. The
finite parser polls without inventing sleeps/retries, while the real serial adapter has a 20 ms
read timeout. The host transport requests passive RTS/DTR from initial Windows port setup rather
than using serial-library active defaults and lowering them later. It never deliberately resets
the board. Even so, an unusable initial response must be retried explicitly; no such result is
promoted to a pass. Before a command, a 100 ms input-validation window discards ordinary complete
startup text but rejects stale binary data. A terminal record or fresh `STATUS` line does not
return the collector immediately: coalesced records are parsed, logs remain separate, and a
100 ms trailing empty-read window resets on every new byte. Extra records, a second terminal,
and partial/non-ASCII/unregulated trailing text fail validation. `STATUS` must have exactly one
fresh, well-formed status line and no binary records. This is a host transport boundary only.

## Working digital microphone mapping

As of 2026-11-26 the operator assigns digital **slot 0 = physical right microphone** and digital
**slot 1 = physical left microphone** for further development. This is an operator-declared working
mapping, not an assistant-derived acoustic calibration or proof of PCM alignment. It overrides no archived
measurement; the earlier blind level probe remained non-discriminating. In `SEQUENCE 0/1`, the selected
input slot is retained as mono and replayed to **both** output channels. On 2026-12-16 the
operator confirmed continuing with this convention without a further mapping trial. See
[microphone-slot-mapping.md](../hardware/microphone-slot-mapping.md).

## Bounded capture

`CAPTURE RAW\n` first captures ten sequential **10 ms** blocks, each 480 frames × 2 slots × 32 bits
= 3,840 bytes; startup reads precede and are discarded. Capture stops before any UART transfer.
The amplifier remains low. ESP32 full-duplex RX needs its clock-producing paired TX to share the
same start/stop state, so all four TX DMA descriptors are preloaded with zeros and TX is enabled
with RX. This internal clock/DMA path is not an audio-playback observation. Any completed block
count on a failed capture is diagnostic only: partial data is neither sent nor promoted to a
successful raw dataset. Fresh text reports RX stage errors and the acquired/transferred counts.
The maximum bounded interval is therefore **100 ms / 38,400 bytes**, not one second and not a
long-duration recording. Each sample-record timestamp is read immediately after that block's
acquisition, not when the record is transferred.

This is a first turn-on turnstile, sized well below the full 520 KiB physical SRAM of an
ESP32-WROOM. Measured startup heap and largest block must be recorded; this sizing is not a product
memory budget. H1b must separately select and justify sizes with drivers, filters, converted stream,
and network/TLS headroom. UART cannot sustain the 384,000-byte/s raw I2S line. Device timestamps are
not independent I2S clock, overflow, continuity, voltage, or acoustic evidence.

Raw records are unmodified S32 stereo slot words. The host reports zeros, clipping, DC/RMS/peaks,
activity, and bit placement as observations, without selecting a calibrated shift from a
trailing-zero histogram. An English scripted host-speaker stimulus and real GPIO34 recording are
required to show physical microphone activity; record integrity alone does not show it.

The repository tool `tools/h1_speech_capture.py` records one explicitly operator-authorized
fixed-geometry run with a bounded digital gain and `both`, host `left`, host `right`, or `none`
output routing. It requires actual geometry/distance and operator series authorization, preserves
stereo host playback/reference plus bounded device PCM in a new directory, and refuses to overwrite
an existing run. Host output uses the existing system volume; the tool does not change it. Digital
gain is not calibrated SPL; host channel labels are **not** physical microphone or I2S assignments.
Recording/real-serial mode is not a synthetic test. `tools/h1_fixed_geometry_analysis.py` reads
preserved run reports, hashes, PCM and host recordings and reports uncalibrated per-slot statistics,
differences and bounded direct Pearson observations. It leaves response, intelligibility, physical
mapping, bit alignment and the H1 gate unverified; serial integrity alone cannot promote them.

The preserved `h1-final-paired-evidence` directory contains final-image/operator records.
The ten completed fixed-geometry runs are the separate sibling directory
`h1-fixed-geometry-20261125-01`; they are not written into the older final-paired directory.
`analysis-v2.json` is the validated derived analysis, SHA-256
`396d984909d8d0cd635378d8390e4e9d69cf5e4dc8f2c362d1451cb2eaa92c7c`. It checks the
reported raw-block shape, file/provenance hashes, the byte-identical literal S32 WAV view, host
routing and recording coverage before reporting statistics. Host reference levels change with gain,
while device slot DC-free RMS remains roughly unchanged and common 10–40 Hz content dominates.
Quiet controls also produce high exploratory direct-Pearson maxima. These results establish no
physical response, intelligible speech, slot mapping, cause of the common content or PCM shift.
The operator explicitly recorded no reliable retrospective run-level audible observation; this is
`NOT RECORDED`, not reported hearing or silence. Host input-channel energy is not an operator
audibility statement. See the H1 evidence summary
for the explicitly qualified disposition; a new run needs its own explicit start authorization.

## Tone

`TONE 3\n` stereo, 48 kHz, 32-bit Philips/MSB slots and a 1 kHz, 20% full-scale phase-continuous sine
for up to three seconds. Both full-duplex channels are enabled during playback as required by
ESP32: TX emits the test signal and one persistent H1-only task drains bounded RX blocks into a
discard buffer. Those samples are not retained, played, or presented as microphone evidence.
`TONEOFF 3\n` uses the same PCM and sequencing but intentionally requests the amplifier low without
an enable call. GPIO27 is requested low during startup and every exit.

All configured TX DMA descriptor contents are explicitly reset to zero before each start so stale tone
or marker data cannot replay. A five-millisecond minimum wall interval and a driver-observed zero-buffer
`on_sent` completion precede amplifier enable; outbound block pacing may extend this interval toward
ten milliseconds. The wall delay alone is not sufficient. The
amplifier is requested low before both channels stop on every exit. A persistent worker is never
forcibly deleted while it might own a driver lock. Its return to the idle semaphore is waited for
after channel disable; failure latches a software error and refuses later audio commands.

Every earlier tone/lead-in write is separated from the final tail by an end-marker block. Its
counter is reset immediately before its own write, and final-silence observation starts only
after exactly one current marker `on_sent` observation. Three explicit zero blocks follow and
exactly three zero-content final-tail events are required. The generated sine is checked against
the complete marker. Any marker/final wait has a 500 ms software deadline and any lead-in stall
sets an error within 500 ms beyond the intended minimum 5 ms; ordinary reads and writes have
100 ms API waits. A successful write is never presented as drain evidence, and no descriptor
identity, full-tone-length RAM buffer, physical underrun measurement, or exact measured end-to-end
timing bound is claimed. Worker/readback errors fail the software gate. Extra/missing marker or
final-silence observations fail rather than being silently accepted.

No sample is intentionally full scale. A suitable BTL speaker must be connected, with `SPKR_L-`
**not** grounded.

The 64-byte tone report is 16 little-endian uint32 values in this order:

1. attempted writes; 2. completed writes; 3. accepted bytes;
4. amplifier-enable calls; 5. amplifier-disable calls;
6. amplifier still requested/accepted as enabled after cleanup;
7. RX still enabled after cleanup; 8. TX driver-message-queue overflow events; 9. write failures;
10. preload error; 11. last write error; 12. zero-content final-silence `on_sent` observations;
13. lead-in zero-content `on_sent` observed flag; 14. tail/placement-drain complete flag;
15. tail/placement-drain error; 16. amplifier GPIO driver/readback error.

Software success requires attempted writes == completed nonzero writes, exactly one enable and one
tracked disable call for `TONE 3` or zero of both for `TONEOFF 3`, final amplifier/RX off,
zero indicated errors/failures, lead-in observed, exactly three
final-silence observations, and completed bounded drain. All nonzero amplifier-enable/disable and
lead-in/drain flags must be exactly one. RX-message-queue overflow handling is a read diagnostic,
not an independent timing measurement. GPIO driver/readback counters do **not** prove amplifier
voltage, BTL safety, audible output, or independent DMA timing.
The queue-overflow wire field covers lead-in, PCM and every explicit marker/tail write. After the
final `i2s_channel_write()` returns, silently repeating DMA may still evict pointer messages that no
software write consumes. Those post-write events are retained in the `H1-QOVF` log's `all_count`
but are not relabelled PCM underruns or software failures. No callback counter establishes an actual
physical DMA underrun. `TONEOFF 3\n` generates the same bounded PCM with the amplifier intentionally
requested low and with no enable call. Its independent host-microphone capture is the controlled
comparison for the enabled `TONE 3\n` run, not an electrical or active-level measurement in itself.
Actual host-microphone acoustic capture is a separate required test for both commands.

### Corrected-assembly observations — 2026-11-26

Evidence roots are ASCII `h1-corrected-wiring-20261126`,
`h1-corrected-wiring-20261126-series-01`, and
`h1-corrected-wiring-20261126-tone-series-01` below the approved host evidence temp directory. Sixteen RAW operations have full ten-block CRC/order success,
zero host overflows and terminal `esp_error=0`. Firmware was not reflashed or modified by those
runs. These new results are not reassigned historical PCM/WAVs.

Two independent enabled/disabled acoustic pairs each show 30 qualifying contiguous 100 ms
(host microphone) windows over both channels in the enabled run and none in disabled. Repeat
operator hearing agrees. Full device writes still record exactly one active queue event in all
four operations: marker 308, stage 4, last-word `01020304`, marker seen once, three tail zeros.
Therefore the new acoustic comparison passes but the explicit-write tone software gate does not.

A six-run literal-raw 1 kHz microphone-stimulus series has a strong reproducible association to
host tone, versus non-stimulus controls; earliest ~60 ms content is nearly common across runs.
It neither distinguishes acoustic pickup from electrical coupling nor establishes MIC-A/B slot
assignment, intelligibility or meaningful PCM shift. All original raw low nine bits are 0x000 or
0x1ff; this does not validate a default `>>8`, `>>9` or a meaningful sensor bit-width. Internal
actual bit-pattern/source-known mapping must be justified before PCM transformation is accepted.
An exploratory local ASR probe omitted explicit rate conversion and uses only tone/quiet 100 ms;
it is not an intelligibility observation. See
[corrected-assembly record](../hardware/h1-corrected-assembly-observations-20261126.md). A final
passive `16-status-final` reports `audio_ready=1 tx_enabled=0`, not an electrical measurement.

### Authorized queue-tail-order A/B execution — 2026-11-26

The above four failing runs and their original image remain unchanged. A subsequent operator-
authorized image, SHA-256
`D1B03A99566579A97641D41FC9B20F219CEBEAE21456BEA55022644306CBCBCD`, submitted the marker plus
three final silence blocks before the polling-only bounded DMA waits and closed its explicit-write
window there. No wire fields, thresholds, pin map, amplifier cleanup or acquisition protocol changed.
Both enabled/disabled real operations report 307/307 writes, terminal `esp_error=0`, 0 active-write
queue events and completed final drain/cleanup. The preserved logs still show `all_count=1`,
`first_event=311 stage=4 last_word=00000000`; no claim is made that this later event did not occur.
Independent host WAV analysis yields 29 contiguous qualifying 100 ms windows (2.9 seconds) per
channel enabled and zero disabled, zero record overflow/clipped sample counts and closed capture
threads. The original ten-window test accepts that bounded positive/negative acoustic comparison;
an auxiliary exact-3-s equality test was an implementation error and has no authority to delete the
2.9-second observation. There is no new listening report assigned to this pair.

Final passive `03-status-final` shows `audio_ready=1 tx_enabled=0 free_heap=215428 largest_free=110592`.
This single A/B pair, not a 10-run soak or electrical test, closes only the bounded tone counter
subcheck on this image. H1 remains open for physical microphone speech/mapping/alignment and
independent prerequisites. The evidence root is `h1-qovf-tail-pacing-ab-20261126` beneath the
approved evidence temp directory; see
[the execution record](../hardware/h1-active-write-queue-diagnosis-20261126.md).

## Serial transport failure semantics

Binary records and application text are sent through a FIFO-progress poll with a 300 ms per-call
software deadline, followed by bounded UART drain waits. A failure disables further writes so a
truncated record cannot later be treated as a complete observation. This protects normal
single-threaded H1 command paths: `uart_tx_chars()` internally takes its driver mutex with an
unbounded RTOS wait, as can IDF channel state calls. The firmware therefore does **not** claim an
absolute software bound for every mutually-exclusive driver call or scheduler fault. H1 permits
one synchronous audio operation at a time, requested with one CLI invocation. Its host deadline
bounds an observation attempt, not the physical driver's response time.

## Result

Terminal payload is `<outcome:u8><reserved:3><value:u32LE><esp_error:u32LE>`; outcome 1 means
capture and outcome 2 tone. Capture `value` is transmitted blocks; tone `value` is the drain flag.
The capture terminal sequence is the required full block count (10), not a claim that partial data
is complete. `esp_error` is the integer ESP-IDF error; zero for the bounded software operation.
Neither a terminal response nor its CRC is a physical H1 pass.
