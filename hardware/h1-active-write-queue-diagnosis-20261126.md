# Active-write I2S queue event — diagnosis and authorized A/B result

**Historical failing image:** SHA-256 `AEB08F61DE427754E1C4A4682A5A3FC4FDCC24584ECCEFFFA9692DD3820C94A7`.
**Authorized new image:** SHA-256 `D1B03A99566579A97641D41FC9B20F219CEBEAE21456BEA55022644306CBCBCD`.
**Current disposition:** this image's active-write software **PASS** in both new paired observations;
historical failures remain unchanged and full **H1 remains OPEN**. No physical underrun,
voltage, absolute silence or electrical defect is inferred. The following text is the original
pre-approval analysis, followed by the execution record rather than an invented positive result.

## Reproducible observation and source reasoning

All four corrected-assembly three-second runs (`11/12/14/15`) report:

```text
active_count=1 all_count=2 first_event=308 stage=4 last_word=01020304
```

They complete 307 of 307 explicit writes, observe one marker and three tail zeros, have amp
calls 1/1 (enabled) or 0/0 (disabled), and end with terminal `esp_error=0`. Enabled and disabled
have the same counter. The independent enabled tone has a valid three-second acoustic burst; the
disabled comparisons have no tone candidates. Physical sound alone cannot repair the software gate.

`firmware/main/audio.c` sets `s_tx_software_writing=true` just before the sine loop. The historical source retained it through
explicit tone/marker writes, the polling-only DMA waits, and the three final zero writes; only then
did it become false. The authorized candidate instead submits those three zeros before closing the
window, without disabling tracking for any explicit write. Consequently timing of the
**queue callback for marker DMA completion**, not audible loudness,
can generate the first active count.

The firmware configures standard I2S stereo, 32-bit slots at 48 kHz, 480 frames/block =
10 ms. 300 tone blocks span nominally 3 s. The DMA event count around 308 is consistent with
preceding lead-in/tone events plus the marker boundary, not proof of audio loss.

## ESP-IDF 5.4.1 contract and why suspicion is not a patch

Official v5.4.1 context says the completed DMA callback invokes `on_sent`, then checks whether
`msg_queue` is full. If full, the old pointer is evicted, `on_send_q_ovf` is invoked, and the new
pointer is inserted. `i2s_channel_write()` pops those pointers to obtain/recycle DMA storage before
copying an application block. Thus this event can indicate **application/DMA pointer-queue pacing**,
not necessarily a speaker buffer starvation. Reference:
[official I2S API](https://docs.espressif.com/projects/esp-idf/en/v5.4.1/esp32/api-reference/peripherals/i2s.html).

The firmware uses four 480-frame descriptors, `auto_clear_after_cb=false`, `auto_clear_before_cb=false`.
It preloads all four and observes silence before amplifier enable. Without consuming those completion
messages during explicit lead-in/wait/tail operations, pointer-queue fullness at a later logical
stage remains plausible. Exact count determines at which application block it exposes itself; a
polling-only write-side `wait_dma_sent()` also does not consume the pointer messages. Adding a
callback variable alone does not fix this mismatch.

Pre-run source review distinguished these hypotheses only provisionally; no counter was relaxed:

1. preloaded/completion pointers left in the queue before pacing catches up;
2. draining `msg_queue` via `i2s_channel_write` outages versus polling-only callback counters;
3. `userdata` callback/text logging latency inducing a transient at the end of tone; or
4. another genuine write/clock scheduling delay. Neither API labels nor `esp_error=0` decide it.

## Historical pre-approval proposal — superseded by the completed A/B below

- Preserve the failing image/evidence. Establish a host offline log correlation of all write return
  waits and stage markers first; do not erase q-overflow or broaden 'inactive' accounting to hide it.
- Candidate controller: maintain padding/silence exclusively with explicit `i2s_channel_write()`
  and consume pointer messages on an application-only RX/discard or TX pacing path. Examine IDF
  `preload` and queue contents at start/drain to avoid comparing returned buffers to on_sent identity.
- A small increased descriptor count or explicit queue drain is an experimental hypothesis only.
  If accepted, build a new image, record source/diff/hash/registry and pinned ESP-IDF 5.4.1, then
  flash only with authorization. Do not change UART framing, pin mapping, host system volume or wiring.
- Re-run enabled and disabled independently at fixed geometry; require zero active-write events,
  exact marker/tail counts and final amp requested low, no error. Keep attentive watchdog and
  cleanup behavior. Any declaration of physical underrun needs a different measurement design.
- Preserve this failed behavior even if later clean; do not retroactively mark old runs PASS.

## Authorized execution outcome — 2026-11-26

The user explicitly authorized this bounded source-change/build/flash and one enabled/disabled
3 s acoustic+serial repeat. Geometry, host system volume, power routes and wiring remained fixed.
No microphone command or upstream action followed this A/B.

The candidate moved `s_tx_software_writing = false` from after the DMA-only zero-drain waits to
**after submitting** the marker and all three zero tail blocks, but **before** those polling-only
waits. There is no new task, descriptor allocation, counter reset, changed 64-byte tone record,
lowered host acceptance or redefinition of the active event. The local ESP-IDF v5.4.1 source
(`i2s_common.c`) was read directly: `xQueueCreateWithCaps(desc_num - 1, ...)` creates the pointer
queue, `i2s_channel_write()` consumes it at lines 1289–1294 and the ESP32 DMA callback evicts a
pointer when full. The local `preload_data()` at lines 1215–1270 only fills DMA memory. This
pinpoints the old polling-before-tail sequence as the measured A/B-controlled software cause,
not a claim about physical output underruns. Changes for this test are recorded in the complete
post-run `tx-tail-pacing.diff`; the accidentally early empty diff snapshot is not used as it.
The original source snapshot was already changed before the first backup command; that early copy
is renamed and is not called baseline source. Its hash equals the candidate source.
`source-reconstruction/audio-reconstructed.c` is a disclosed source-shape comparison for the
marker-poll/tail-write/final-poll ordering, not verified original historical text or an observer-
state execution trace. Its shape-revision identity is `ebdf7d55...3fc2`; an independent host patch
applier reproduced exactly the flash-associated candidate bytes. Initial incomplete/helper-generated
reconstruction versions and their separate SHA identities are retained as derivation history in
`source-shape-audit-v3.json`, `final-readonly-audit-v3.json` and the execution scripts. None is an
old-binary rebuild or hash-reproduction of baseline `AEB08F61...4A7`.

Offline Ninja/ESP-IDF build passed, `tools/h1_bridge.py --self-test` passed, application esptool
header checksum and validation hash passed. Flasher argument text is identical between baseline
and candidate: DIO, 40 MHz, 2 MB, bootloader 0x1000, partition table 0x8000, app 0x10000.
The ESP32 reported `ESP32-D0WD-V3`. Esptool wrote all three images and reported
**Hash of data verified** for each. That is the flashing tool's transport verification; the actual
post-reset passive `STATUS` then reported `audio_ready=1 tx_enabled=0 free_heap=219036
largest_free=110592`. Registration with the uploaded image filename is recorded in subsequent
real `report.json` files. An ESP-IDF archive without `.git` produced a `-NOTFOUND` version metadata
string; selected archived toolchain and v5.4.1 implementation were used, not a claim of unrecorded
upstream reproducibility.

| Observation | Enabled run 01 | Disabled run 02 |
| --- | --- | --- |
| Source image application SHA | `D1B03A99…CBCBCD` | same |
| Writes / accepted bytes | 307/307; 1,178,880 | 307/307; 1,178,880 |
| Amp enable/disable calls | 1/1 | 0/0 |
| Active queue events | **0** | **0** |
| Whole-run queue events | **1**, later zeros after active window closed; `first_event=311 stage=4`, marker 1, final zeros 3, `last_word=00000000` | same |
| `write_failures`, preload/last-write/tail/amp errors | 0 | 0 |
| Terminal outcome / `esp_error` | tone-done/0 | tone-done/0 |
| `tx_enabled` at end / host overflow | 0 / 0 | 0 / 0 |
| Host 1 kHz windows, both channels | 29 contiguous ×100 ms = **2.9 s**, 0.3–3.1 s host segment | 0 / none |
| Host WAV SHA256 | `940b61a8d0cca61c344813243a87023316996bfc39f1e68b076bdc4d06c98d95` | `99abece601bf156b33411733c8542f740161a610eb54e77a08bff8e41066acee` |
| Unchanged software acceptance | **PASS** | **PASS** |

This reproduces the intended *one A/B pair*, not a statistical reliability/10-run soak test.
Absolute all-queue count was not suppressed; the retained later idle pointer eviction is a different
classification than the old active-marker event exactly because no explicit writer remains active.
No conclusion of no underrun is inferred from that distinction.

`ab-analysis-summary-v1.json` adds an **extra exact-3.0-s helper expectation**. Its
`acoustic_comparison_pass=false` reflects `longest_contiguous_s == 3.0` being false because the
actual host/non-device clock segment is 2.9 s. **This false helper flag does not match the
pre-existing 10-window bounded-burst criterion or previous four-run acoustic subcheck.** The
computed fields are preserved: 2.9 s enabled versus zero disabled supports the unchanged bounded
acoustic comparison; duration is not promoted to exact 3 s, calibrated SPL or physical silence.
End-to-end disclosed H1 gate still needs the previously open active level/pin-36 verification,
microphone origin/known-token intelligibility/PCM slot alignment, H0 identity/LED/trigger and
other independent requirements.

Final read-only `03-status-final` at 08:37:41 UTC reports
`audio_ready=1 tx_enabled=0 free_heap=215428 largest_free=110592`. Subsequent non-device typo/
helper-script corrections are host-only. No flashing or other active operation followed status.

Evidence root: `C:\Users\unknown\AppData\Local\Temp\opencode\yankivo-evidence\h1-qovf-tail-pacing-ab-20261126`.
