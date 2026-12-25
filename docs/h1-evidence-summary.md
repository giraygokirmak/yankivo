# Yankivo H1 evidence summary

**Evidence disposition dates:** 2026-11-25 baseline; corrected-assembly observations and authorized
queue-order A/B execution 2026-11-26.  
**Authoritative requirements:** [requirements v1.4](requirements-v1.4.md).  
**Procedures:** [test-plan.md](test-plan.md).  
**Current product status (2026-12-25):** the end user physically accepted the full working wake →
capture → STT → OpenClaw → TTS → Voice HAT product. See [final acceptance](product-acceptance.md).
The report below is a preserved **H1 historical diagnostic disposition: FAIL / gate open at its
2026-11-25/26 evidence dates**. It does not describe the current product as untested and its H1
limits are not reopened as product work. The sole tracked follow-up is plaintext NVS credentials.

**Original disposition:** **H1 FAIL / gate open at that snapshot**. This summary preserves both historical pre-correction
results and the separately identified corrected-assembly results in §8. Section 9 records the
subsequently authorized image replacement and one executed A/B pair. It is not a substitute for
preserved primary artifacts or a claim that unexecuted tests passed.

## 1. Historical artifact identity and evidence rules

The historical final corrected-assembly image before the separately authorized A/B used the pinned
ESP-IDF v5.4.1 toolchain and was built and flashed to COM7. Its application binary SHA-256 is:

```text
AEB08F61DE427754E1C4A4682A5A3FC4FDCC24584ECCEFFFA9692DD3820C94A7
```

Its ELF SHA-256 is
`3B6CB8A0D99598079AC464D1795C17B23104D73D5717E4D1E4E1B350595B6E96`.
The corresponding build log, flash log, source/artifact hashes and diagnostic runner versions are
under `C:\Users\unknown\AppData\Local\Temp\opencode\yankivo-evidence\h1-final-paired-evidence\`.
Each referenced subdirectory below belongs to that root unless a separate historical run is named.

A build, flash/CRC, serial result, GPIO readback, DMA callback, counter or terminal response is
**software/diagnostic evidence only**. It is not audible output, intelligible microphone capture,
electrical voltage, BTL safety, or proof of a physical pin mapping. `ACOUSTIC` here means an actual,
**uncalibrated** host-microphone/speaker observation, not calibrated SPL or device audio origin by
assumption.

Host collector source changed between some runs for diagnostic tooling only. Exact firmware and
host-tool identities are in `artifact-sha256.txt`. Tool changes after the final firmware write do
not retroactively change the device image.

## 2. Real-device results

| Item | Qualified disposition | Recorded observation and artifact | Required remaining evidence |
| --- | --- | --- | --- |
| `H1-MICRAW-001`: bounded raw transport | **PASS — SERIAL-HIL record/CRC/sequence only** | `raw/report.json`: 10 ordered blocks plus one terminal; 3,840 B each, 38,400 B / nominal 100 ms, 4,800 frames/slot, `esp_error=0`. A raw PCM and literal S32 stereo WAV view are preserved. Timestamp gaps are software read-return timestamps at nominal 10 ms, not an independently measured I2S clock/DMA continuity trace. | Physical microphone response, intelligibility, independent channel mapping, alignment/shift and H0 visual identity/wiring. |
| Device-generated tone, full explicit-write driver health | **FAIL — SERIAL-HIL** | `tone-enabled/report.json`: 307/307 writes, 1,178,880 B accepted, enable/disable calls 1/1, GPIO error flag 0; **one active-write driver-message-queue event**, not zero. `tone-disabled/report.json`: same writes, enable/disable calls 0/0, **one active-write event**. In both raw logs the event is at DMA count 308, stage 4, with full end marker `0x01020304`; `all_count=2` includes a later post-write silent-DMA event. Final drain and three zero-content events completed and terminal `esp_error=0`, but the counter does not satisfy the software gate. No physical underrun is measured. | Fix/diagnose explicit marker/tail queue sizing or driver handling, then re-run with zero active-write queue events under the full-scope rule. Do not reinterpret the marker itself as an audible or electrical defect. |
| `H1-SINE-001`: independent speaker acoustics | **FAIL — host test cannot satisfy tone-with-enable and enable/disable comparison** | Independent host recording with zero recording overflows covers both bounded operations. `tone-enabled/host-acoustic-analysis.json`: WAV hash `fe0a2f266c21abc8084b417b0117cd3b2fa4b36214c7170788163d4150ef5893`, zero candidate 100 ms windows and zero contiguous qualifying seconds. `tone-disabled/host-acoustic-analysis.json`: WAV hash `8bb64676bb973f135e266560600fb22e901e939e2051e3348121b87020e14d09`, also zero. Analysis uses 1 kHz coherent-energy ratio >0.55, RMS >0.001 of full scale and a bounded coherent burst. | Positive audible 1 kHz only in the intended physically enabled configuration and independent silence in the disabled case, with documented host geometry. This negative outcome cannot identify a speaker, amplifier, wiring, I2S or pin defect. |
| Host acoustic test-path sanity reference | **PASS — only detector/host path sensitivity** | `..\h1-active-write-qovf\host-speaker-reference\reference.wav` and `analysis.json`: a known **PC-speaker-origin** 1 kHz reference has coherent ratios around 0.707 and adequate RMS, independently of the device. It proves only that the host microphone/analysis can detect such a tone. | This is not Yankivo speaker evidence and cannot be used as the enabled tone. |
| `H1-MICIND-002`: real physical stimulus | **FAIL / NOT VERIFIED — physical response not established** | `speech-overlap` has a real, non-silent repeated excerpt of the preserved host-speaker stimulus beginning at source offset 0.9 s. Host output/reference began `14:52:55.035730Z`; bounded device command began `14:52:55.337824Z`; output completed `14:52:58.045952Z`. The nominal device acquisition is approximately 120–220 ms after its UART command, allowing scheduling/driver uncertainty; host reference energy is demonstrated. `speech-no-intentional-stimulus-corrected` passed transport with intentional stimulus explicitly false. | No intelligible speech WAV was established. No per-microphone stimulus position or distinct physical microphone response was recorded; channel mapping and bit alignment therefore remain unverified. Geometry/distance are **NOT RECORDED**. |
| Real host-speaker reference for the microphone test | **OBSERVED — real host-speaker playback/reference, not device response** | Stimulus SHA-256 `B63776BD5A736D3D4D324107E1BE80B86238E04070A155271EB37340F74C94AD`; actual played buffer `D2C436CB...7D43` (full identity in `speech-overlap/stimulus-run.json` and `artifact-sha256.txt`). Simultaneously recorded host reference `f1e48ded8fa442166cf1f353794b4c1c2293e51bd9bce49dde99c812da0a7da0`, zero recording overflows. | Device capture does not inherit validity, speech intelligibility or physical origin from the valid host reference. Clocks are not independently synchronized. |
| `YKV-AUD-002`: 32-bit meaningful-bit position | **FAIL / NOT VERIFIED** | Stimulus/control slot RMS and bounded correlation results are preserved. No shift is applied to raw files or accepted as calibration. In the explored host-reference window maxima are approximately 0.072/0.081, while stimulus/control RMS differs by less than 0.0001 full scale; no intelligible response or mapping establishes meaningful alignment. These observations cannot diagnose a wiring, driver or clock cause. | A separate stimulus at each physical microphone, documented positions, independent response/channel mapping, intelligible device WAV and then an evidence-based alignment/shift. |
| Status and memory observations | **OBSERVED — instantaneous only** | Initial `status-initial/report.json`: `audio_ready=1 tx_enabled=0 free_heap=219036 largest_free=110592`. This confirms a status response; no evidence of actual TX electrical/audio activity. | Heap minimum/lifetime high-water, ring capacity/placement, TLS-connection count and H2c memory acceptance are not measured. |
| Electrical | **NOT MEASURED — sponsor waiver** | No continuity, pin-36 resistance or loaded-voltage result was measured. `YKV-HW-007` meets only its documentation waiver criterion. | Required unpowered visual wiring/pin/BTL/power checks and behavioural enabled/disabled acoustics are **not** waived. |

## 3. Verified bounded microphone observations

`paired-mic-analysis-verified.json` analyzes the preserved 100 ms stimulus capture and corrected
silent-control capture; its SHA-256 is
`68a47711c7915f257c7550c75ef0fc8b4f51669bb0f0fdedcf0e2da178422a20`.
`paired-mic-analysis-cross-check.json` recomputes all 502 recorded windows against the preserved
RAW/WAV files using an independent scalar Pearson formula. Its maximum absolute difference is
`1.25e-16` under a `1e-12` numerical comparison tolerance; this is round-off, not an acoustic
threshold or physical-response result. Stimulus RMS is `0.00792680` / `0.00768919` full scale in the two slots; control RMS
is `0.00789584` / `0.00762991`. In both runs the slot-to-slot correlation is about `0.992`.
This is an observation of two very similar slot signals, not proof that two microphones work.

Host reference has demonstrated non-silent energy. In the bounded host-reference search from
0.400 through 0.650 s (1 ms sampling stride, Hann-windowed Pearson), maximum correlations are
`0.07163617` for slot 0 and `0.08145773` for slot 1, both at 0.604 s. These values alone neither
prove nor identify lack of a microphone: the acquisition edge is not independently synchronized,
the stimulus was not assigned to each physical microphone, no intelligible device-origin speech
was established, and correlation cannot distinguish a wiring/clock/driver/physical placement cause.
They establish no required shift; pure scaling has no effect on Pearson correlation.

An earlier, partially completed exhaustive procedure and intermediate FFT trial generated derived
JSON files. Their correlation values are withdrawn, including inflated values from differently
defined, sliced/wrapped comparisons. They are preserved for procedure history only. The original
completed intermediate analysis has SHA-256
`ba61d609ae9bf1452a5428fa98926fccdb600e09ab2c18e8041868c03dddcf91`; do not use it for acceptance.
The old `speech` subcommand was likewise unsuitable for physical-response proof and is removed.

The first silent-control file wrongly reports `physical_stimulus_played=true`; it is retained as
a procedure-error record, not corrected retroactively. The new `speech-no-intentional-stimulus-corrected`
run explicitly records both `physical_stimulus_played=false` and `intentional_stimulus=false`, and
is the analysis control. The accepted host tool now requires a full 64-hex firmware hash, which
prevents a new incomplete hash label. Complete source/tool identities are recorded separately
from the firmware hash; this tooling does not change the device image.

## 4. Fixed-geometry level/channel intervention series

Ten real operator-authorized runs completed under fixed, approximately 10 cm centred/opposite
geometry in `h1-fixed-geometry-20261125-01`: two quiet controls, two runs at each gain 0.08/0.30/0.80
with identical material to both host channels, and 0.80 to host-left/host-right separately. Each
contains ten ordered CRC-valid device blocks, 38,400 raw bytes/4,800 frames per slot, terminal
`esp_error=0`, and read-return timestamp gaps nominally 10 ms. Host playback completed with zero
host-recording overflow and no worker left running. The literal stereo S32 WAV payload is checked
byte-for-byte against the preserved RAW bytes in the derived analysis. These are transport/file
integrity results, not a claim of sustained streaming or I2S physical timing.

Host input gain demonstrated a real level change: aggregate host-reference RMS per input channel is
approximately 0.0046–0.0048 at gain 0.08, 0.0088–0.0095 at 0.30, 0.0140–0.0152 at 0.80 (both output
channels), and 0.00056–0.0010 at quiet controls. The single-sided host-left/right host recordings
also have non-silent energy, with leakage/environment and actual physical loudspeaker behaviour
left uncalibrated. Neither the host buffer labels nor its input channel indices establish a physical
microphone direction.

Across all ten runs, device slot DC-free RMS remains approximately 0.00518–0.00540 full-scale S32,
with largest analysed non-DC spectral bins consistently at 10/20/30/40 Hz for both slots and
slot-to-slot correlations about 0.9904–0.9934. It does not reproducibly follow the host gain or routing change.
The bounded Hann/direct-Pearson maxima are recorded only for null-result diagnostics. **Quiet
controls themselves reach maximum values at least 0.913 (quiet start) and 0.884 (quiet end)
across slot/reference-channel pairs; therefore
similarly high values in stimulus runs are not positive acoustic evidence.** Correlation does not
identify bit alignment or cause, and pure arithmetic scaling cannot select a shift.

This fixed centred geometry cannot supply isolated per-microphone position targeting. The series
does not prove that either physical microphone failed, that its slot is isolated, that the wiring is
wrong, or that any host input side maps to a device slot. Following an explicit operator question,
no reliable retrospective run-level audibility observation is available: **NOT RECORDED**, not
reported audibility and not evidence of physical silence. A future live operator observation must
be recorded separately from buffer submission, host-reference response and device capture.

Derived analysis: `analysis-v2.json`, SHA-256
`396d984909d8d0cd635378d8390e4e9d69cf5e4dc8f2c362d1451cb2eaa92c7c`. This report does
not pass H1; no additional physical run or firmware change was made during analysis.

## 5. Why the tone software result is not reported as PASS

The queue diagnosis was refined during testing. An earlier image explicitly disabled active-write
accounting **before** the final marker/tail writes, making its zero active count an incomplete
observation. The final image retains tracking through every explicit write; only silence repeating
after the last write is outside that window. Its `active_count=1` is therefore the current result.
The raw event at DMA 308 with the complete marker does not, by itself, prove physical underrun,
audible audio loss, a wire fault or GPIO physical level. It nevertheless fails the defined software
counter check and is not discarded because terminal `esp_error=0`.

The four-silent-descriptor configuration, bounded driver-copy/pacing and amplifier request/readback
latches are diagnostic design decisions, not electrical or acoustic proof. A previous 16-descriptor
experiment did not remove the queue event and is not the current image configuration.

## 6. Rejected/clarified runs and historical limits

- The first `speech-a` replay finished its 100 ms device capture before the intentional utterance;
  the later `speech-active-*` scripts also initiated device collection after blocking host playback.
  Neither timing pattern is accepted as a physical microphone-response test.
- Some intermediate raw reports have truncated firmware-hash labels. They are renamed with
  `HASH-TYPO-NOT-FINAL-EVIDENCE` under their original run roots. No past file/report hash is rewritten
  to make it appear valid.
- Tone runs with a narrower queue counter on image
  `86E5A82220303EF790EBC71651DBF543F29F660EABB657DD898772A001B8E639` are historical intermediate
  observations. They cannot replace the final full-scope measurement.
- Earlier reports of `EF/0D` and watchdog termination are historical observations on other images,
  not systematically reproduced recurrent failures of this final image. No causal diagnosis is made
  from them, and no H4 watchdog acceptance is inferred.

## 7. Gate disposition and required user involvement

**Overall H1: FAIL.** Raw serial transport is the qualified successful subcheck. The current
full explicit-write tone driver check fails, speaker acoustics fail to demonstrate the required
positive burst, and microphone response/intelligibility/per-microphone mapping/alignment are not
verified. During the historical USB-only series, BTL wiring, the service cable and unpowered
installation were operator-confirmed. On 2026-11-26 the operator disclosed wrong-pinout-based
earlier wiring, reported unpowered correction of all seven routes and a changed VIN-to-HAT-pin-2
power route. The old general pin review/power description cannot qualify the current assembly.
Actual controllable LED identity/pattern verification and the removable H1–H3 test trigger remain
incomplete; new physical-route power inspection and explicit active-run authorization are pending.

`H1b` DSP/conversion/VAD/overrun work does not start on this failed baseline. Real STT/TTS/OpenClaw
calls remain **BLOCKED**: no real endpoint, upstream identity or credentials are supplied, and
H1 has not closed. No backend, Protocol A bridge, local database or helper runtime is added.

On 2026-11-25 the operator supplied top-view identity images of the Voice HAT and separate
left/right microphone board, plus the ESP32-WROOM-32 carrier. The operator stated that the physical
firmware pin assignments appeared correct and that the then-current arrangement used USB only with
no external VIN/5 V supply. On 2026-11-26 the operator disclosed that earlier physical wiring had
used a completely wrong pinout image. The old general apparent-correct review is therefore WITHDRAWN;
it cannot validate the present assembly or the historical samples.

After disassembling the connections while unpowered, the operator reported tracing all seven
corrected signal/rail routes and reobserving the service cable, separate BTL terminals and absence
of loose conductors/visible shorts. The operator then explicitly identified NodeMCU VIN→HAT physical
pin 2 as the new power path from the reported single USB 5 V/2 A input, with pin 4 unused. A second
independent supply's absence, unpowered completion/rechecking of this power path and its present
power state are NOT CONFIRMED. These reports are preserved in
[h0-wiring-correction-20261126.json](../hardware/h0-wiring-correction-20261126.json). Generic pinout
illustrations now have retained bytes/checksums and use limitations in
[hardware/references/README.md](../hardware/references/README.md); they are not wiring photographs,
board-revision proof, electrical measurements or test authorization. No new run or firmware write
followed this correction/document update.

The operator subsequently explicitly confirmed that the microphone-board service cable is
installed, `SPKR_L-` is not grounded, and both speaker wires connect directly to the amplifier
BTL outputs. These later statements are recorded as `OPERATOR-OBSERVATION`; they do not grant an
independent electrical or microphone-response pass. The earlier planned separate-position
intervention was superseded by the actual fixed 10 cm, centred/opposite geometry; the operator
explicitly authorized the completed bounded level/host-channel series. No new run or firmware write
was performed after that historical series.

The operator record [h0-physical-inspection.md](../hardware/h0-physical-inspection.md) remains
**PARTIAL**, pending actual LED identity/polarity, removable-trigger/state evidence and precise
board/supply identification. The 2026-11-26 corrected-assembly operator report subsequently
confirmed single USB input, absence of an external 5 V source, unpowered continuity checking and
VIN-to-pin-2-only routing. It does not supply a DMM/numeric resistance result or adapter label.
See §8 for that distinct assembly's real commands and acoustic tests; no historic PCM/WAV was
reassigned to it. No rewiring, power-source change or physical BOOT/button operation was performed
by this document update.

## 8. Corrected-assembly evidence, 2026-11-26

The primary, full trace is
[corrected-assembly observation record](../hardware/h1-corrected-assembly-observations-20261126.md).
This section supersedes §7's statements that no new run had followed correction and that enabled/
disabled acoustic evidence or an active-run authorization was absent. It does **not** retroactively
rewrite the historical measurements in §§2–6.

### 8.1 Authorization and identity boundary

The operator reported continuity checking while unpowered, no external 5 V source, actual-label
correct routes, a single reported NodeMCU USB 5 V/2 A input and VIN→HAT pin 2 only (pin 4 unused).
There is no adapter-label, numeric resistance, voltage or full photographic evidence. These are
not DMM evidence or proof of electrical adequacy. The original general pin-review PASS remains
withdrawn. Exact board/HAT revision, controllable LED details and removable H1–H3 trigger remain
open.

The operator explicitly authorized unattended host speaker/microphone use and acoustic judgment by
the assistant; a human listening report is supplementary, not a required gate on tool-based work.
The fixed opposite/centred approximately 10 cm geometry, existing system volume, existing wiring
and reported power route were retained. No alternate stimulus location, connector change, power
change, second intentional 1 kHz source or bystander recording was introduced.

Evidence roots are `h1-corrected-wiring-20261126`,
`h1-corrected-wiring-20261126-series-01`, and
`h1-corrected-wiring-20261126-tone-series-01` under the host's
`AppData\Local\Temp\opencode\yankivo-evidence`. They are distinct from all historical runs.
`16-status-final/report.json` recorded
`STATUS audio_ready=1 tx_enabled=0 free_heap=215428 largest_free=110592`. This final passive
observation is a software state report, not voltage or complete physical proof of amplifier silence.
The earlier `00-status-initial` report contains a truncated firmware-hash label; the later reports
and the literal binary file use the full named hash, and the old file is not rewritten.

### 8.2 Raw transport and speaker observations

All sixteen new RAW operations contain ten CRC-valid ordered 3,840-byte blocks, terminal
`esp_error=0`, zero host-recording overflow and completed workers. Bounded real transport passes;
physical clock continuity, DSP conversion, intelligibility and slot origin are still unverified.

The two new enabled runs each produced **30 qualifying contiguous 100 ms host-microphone windows =
3.0 seconds** in both channels. Both paired disabled runs have **zero candidate windows**. The
repeat pair additionally has an operator report of audible/not audible. For repeat enabled channel
0, candidates span 0.3–3.2 s after the 07:27:41.003786 recording/serial start. Exact physical/
electrical edge time and calibrated sound level are NOT MEASURED. Raw stereo hashes are
`d3ddf6ec…936dbc` / `37f9119d…c18fd9` and `779b0d71…66eef1` / `cc8e5bcc…a5b0`; full hashes are in
the record. `tone-analysis-summary-v2.json` summarizes the lossless per-channel derivations.
The host result supports **AMP_ENABLE-associated controlled acoustic comparison**, not a wire-level
voltage proof. Zero candidates and operator non-audibility are not absolute physical silence.

The integrated amplifier result nevertheless remains **FAIL**: each of the four corrected-assembly
runs records 307/307 writes and one active-write driver-message-queue event, so
`DRIVER_OR_GPIO_ERROR` under the existing gate. All show stage 4, first event 308 and marker word
`01020304`, one marker plus three final-zero events; the acoustic result does not waive this
software failure. A later measured DMA pointer-queue explanation cannot retroactively pass this
image's existing full-write counter contract.

### 8.3 Microphone input: positive stimulus association is not physical acceptance

The new ten-run speech series has valid transport but no reliable device tracking of host gain or
output routing. Device slot RMS stays about 0.0053 and correlation remains high also in quiet
controls. This is not intelligibility or microphone-response acceptance.

The additional six-run 1 kHz host-stimulus series ({`quiet, both .30, host-left .80,
host-right .80, both .30 repeat, quiet`}) includes independent simultaneous host reference WAVs
and six new device RAW hashes. The source WAV is SHA-256
`0daccd923c5093016d16a1eb5b0250393b561a393d7b662764e3b04996a88166`. Host reference clearly
contains 1 kHz during stimulus. Whole-capture coherent amplitude at 1 kHz in literal int32/2^31
scale is `1.73e-5…3.62e-5` for quiet versus `0.002764…0.004665` for stimulus in the device slots.
A readonly cross-check reports fraction of centred 10 ms power projected at the bin-centred 1 kHz:
quiet `0.00027–0.01097`, versus `0.8984–0.9998` during every final-30 ms stimulus window.
**A reproducible stimulus-associated raw digital response exists**, not merely a serial CRC pass.

However, the first 60 ms of quiet and tone captures has within-slot correlations of at least
0.99985. The latter response cannot alone distinguish physical microphone pickup from common
electrical/digital coupling. Left/right playback does not separate the two slot responses under
the fixed geometry; both respond similarly. Neither `slot 0`/`slot 1` can be assigned MIC-A/B.
No gain-linear calibration or clock synchronization is claimed. It remains
**H1-MICIND-002 PARTIAL / NOT ACCEPTED**; there is no known-spoken-token intelligible device WAV.

The original raw is preserved unshifted; `analysis-v1.json` and
`device-tone-spectral-v1.json` have SHA-256 `a4a2c024…72f113` and `323ef873…a51dc0` respectively.
All 57,600 slot words have low nine bits only `0x000` or `0x1ff`. This is a structured storage
pattern, not proof of meaningful 23-bit ADC resolution or any mandatory shift. The initial
assistant-proposed `>>8` meaningful-alignment hypothesis is **withdrawn**. Standard I2S, pure
scaling, RMS, correlation, and an ASR output cannot select PCM alignment.

An attempted local open-model ASR check of 100 ms tone/quiet fragments produced no text, but did
not use a known complete spoken token and omitted an explicit nominal-rate-to-model-rate conversion
when calling the library. Therefore that result is **procedure-limited; NOT USED for acceptance in
either direction**. No actual product STT/TTS/OpenClaw request was sent and no transcript is
invented.

### 8.4 Pre-A/B integrated disposition (superseded only by §9 for tone counters)

**H1 remains FAIL / OPEN.** Raw transport and the controlled enabled/disabled host acoustic
comparison are passing subchecks; the software tone counter still fails. Microphone physical
origin/intelligibility, independent two-microphone response/map, known PCM alignment, H0 identity/
LED prerequisites and removable trigger remain open. Future firmware fix/flashing, new geometry,
longer speech capture or different physical stimulation requires separate approval. H1b and actual
upstream integration remain blocked; no backend bridge, database, production helper runtime or fabricated
service identity/configuration has been added. The standalone host analysis scripts and temporary
local diagnostic model are explicitly experimental instrumentation, not a product STT service.
The queue-source diagnosis is recorded separately in
[active-write queue diagnosis](../hardware/h1-active-write-queue-diagnosis-20261126.md); it was an
unexecuted design observation at that point in the record. The subsequently approved, executed A/B
is recorded next.

## 10. Operator working slot assignment and H1b preparation — 2026-11-26

After the simultaneous 5 s blind probe did not enable an assistant slot identification, the operator
states that both microphones work, defers physical direction work and declares **digital slot 0 = physical
right microphone; digital slot 1 = physical left microphone**. Subsequent code/tools may use these
labels for this convention. The declaration does not change the archived blind result (`INDETERMINATE_NO_SLOT_SELECTED`)
into a detected mapping, nor establish raw S32 meaningful alignment or intelligible speech. See
[microphone-slot-mapping.md](../hardware/microphone-slot-mapping.md). `SEQUENCE 0/1` always replays
the selected diagnostic slot to both speaker channels; this is not a speaker-direction command.

**2026-12-16 operator update:** the operator confirmed H0 is closed and that development
continues with the working slot convention above without a further mapping trial. Historical
H0/H1 dispositions and evidence categories in this summary are unchanged.

The operator authorizes continuing development with this physical-deferral decision. The initial
implementation increment is labelled **H1b development preparation, not H1b acceptance**: separate,
host-testable filtered 48 kHz stereo to 16 kHz mono S16 conversion, bounded ring with visible tail
truncation and fixed-parameter 20 ms energy VAD. AEC/barge-in and backend relay remain out of scope.
H1 stays **FAIL / OPEN**, and real-device H1B-CONVERT/UART/VAD/OVERRUN hardware evidence remains to
be observed separately. No new firmware was flashed or live audio run triggered by this disposition.

## 9. Authorized tail-pacing A/B execution — 2026-11-26

The operator explicitly authorized a narrowly scoped source-order change, new COM7 image flash and
**one** enabled/disabled nominal-3-s acoustic+serial pair. Wiring, reported single supply, host
system volume, centred/opposite approximately 10 cm geometry, device tone, UART report and
microphone 100 ms diagnostic capture implementation were unchanged. No new microphone command,
physical targeting, power control, longer speech capture or upstream integration was performed.

### 9.1 Candidate and flashing identity

The new application binary and ELF SHA-256 are respectively:

```text
D1B03A99566579A97641D41FC9B20F219CEBEAE21456BEA55022644306CBCBCD
3499D362426C833BA6BCA225B61374B83945623840F27CFD5253F501691F2EF5
```

Flashed candidate `firmware/main/audio.c` SHA-256 is
`60db65593fb4c40fbfb8877796c2cfd8f9f8539d253dfd6866bea24c69810362`.
Local ESP-IDF v5.4.1/Ninja build succeeded. Its application is 242,016 bytes, DIO/40 MHz/2 MB; esptool
reported valid image checksum and validation hash. Flash parameters are byte-identical to the
preserved original flasher parameters: `0x1000` bootloader, `0x8000` partition table, `0x10000`
application. Flash logs report all three **Hash of data verified** results followed by hard reset.
Post-reset passive `00-status-postflash` returned
`audio_ready=1 tx_enabled=0 free_heap=219036 largest_free=110592`. That is software boot/state and
flashing-tool verification, not GPIO/physical-output evidence. The initial invalid-workdir build and
other non-device typo attempts are retained with execution logs; they are not counted as new runs.

The first alleged baseline `audio.c` archive was actually taken **after** editing; it has candidate
hash `60db6559...0362`, was renamed `candidate-early-copy-DO-NOT-TREAT-AS-BASELINE.c`, and is not
used as original source. The original application image `AEB08F61...4A7` remains byte-preserved.
`source-reconstruction/audio-reconstructed.c` presents only a disclosed marker-poll/tail-write/
final-poll comparison shape; it is not the lost exact old source or an observed old observer-state
trace. The generated non-empty `tx-tail-pacing.diff` was independently applied in memory and
reproduced exactly the candidate bytes. `source-shape-audit-v3.json` retains earlier derivation
identities; `final-readonly-audit-v3.json` independently revalidates the source, two binaries, four
WAV channel analyses and documentation. No deterministic baseline rebuild or original-source hash
is alleged. Host-only draft-checker failures did not execute device/audio operations or change
acceptance criteria and are not counted as new runs.

### 9.2 Measured difference and acoustic preservation

For context, the local exact v5.4.1 driver implementation creates a `desc_num - 1` TX pointer
message queue. `i2s_channel_write()` consumes its messages; `i2s_channel_preload_data()` alone
does not enqueue pointer messages. The old operation order waited for completion before submitting
tail writes. The new order submits the marker and three zeros via the existing paced writer first,
then sets `s_tx_software_writing=false`, then performs the unchanged bounded polling-only waits.
Counters, 64-byte tone report, amplifier error handling, worker cleanup and all software thresholds
remain unchanged. Every explicit write remains inside the active measurement window.

| Observation | `01-tone-enabled` | `02-tone-disabled` |
| --- | --- | --- |
| Sha-256 identity | `D1B03A99...CBCBCD` | same |
| Writes; accepted bytes | 307/307; 1,178,880 | 307/307; 1,178,880 |
| Amp enable/disable; still-on readback | 1/1; false | 0/0; false |
| `tx_driver_message_queue_overflow_events` | **0** | **0** |
| Queue log | `active_count=0 all_count=1 first_event=311 stage=4` | same |
| Same log: last word, all-DMA, marker, tail zeros | `00000000`, 311, 1, 3 | same |
| Writes/errors/preload/tail/amp flags | No indicated error; terminal `esp_error=0` | same |
| Final drain, lead-in, RX-off at end | Completed; true; false | same |
| Host duration/overflow; worker alive after stop | 5.49 s / 0; false | 5.50 s / 0; false |
| Host clipped samples, each channel | 0 | 0 |
| Actual host 1 kHz qualifying windows | **29 contiguous 100 ms = 2.9 s**, per channel, begins 0.3 s | **0**, both channels |
| Original stereo host WAV SHA-256 | `940b61a8d0cca61c344813243a87023316996bfc39f1e68b076bdc4d06c98d95` | `99abece601bf156b33411733c8542f740161a610eb54e77a08bff8e41066acee` |
| Existing bounded tone **software** subcheck | **PASS** | **PASS** |

The A/B change is supported as the fix for the measured **active-write pointer-queue event**, not
as an inference that all physical underruns are absent. Each later one-pointer event is explicitly
retained as `all_count=1`, occurring after explicit writes ceased, and is not misreported as zero.
The role of these DMA-callback events is not an electrical, voice, GPIO or SPL measurement.

`ab-analysis-summary-v1.json` unnecessarily introduced `longest_contiguous_s == 3.0`; its top-level
`acoustic_comparison_pass=false` is therefore a helper **threshold-implementation defect**, not
absence of measured tone or an H1 acoustic pass/fail rule. Measured 2.9 s and zero candidates are
unchanged. `acoustic-reconciliation-v1.json` preserves this distinction. The pre-existing
`h1_audio_analysis.sine_analysis` criterion requires 10 contiguous 100 ms windows; all four new
channels of analysis were independently rerun and classifications/candidate lists match. It yields
a bounded acoustic **positive/negative comparison PASS** (2.9 s enabled; zero disabled), not an
exact-3-s host-clock claim. The helper now calls that existing criterion without deleting the old
raw summary. No new operator listening observation is assigned to this pair. The still-open
**verified active level/pin mapping** prerequisite is not closed by uncalibrated AUD/HIL evidence.

`closeout-source-and-runs.json` revalidates the original serial reports, WAV/sample losslessness,
three flash verifications, terminal cleanup and final passive state without any new device command.
The last device operation is passive `03-status-final`:
`STATUS audio_ready=1 tx_enabled=0 free_heap=215428 largest_free=110592`.

### 9.3 Final requirement boundary

**Overall H1 remains FAIL / OPEN**, while the corrected assembly's bounded raw serial transport and
new-image tone software/acoustic subchecks pass. The unqualified microphone physical origin,
intelligible known-token speech, MIC-A/B mapping and accepted meaningful PCM shift are unchanged.
H0 exact board/HAT revision, complete wiring photographs, LED identity/polarity/controllability,
power-route adequacy/applicability and removable trigger/state documentation remain incomplete.
A measured DMM voltage/resistance and actual physical underrun are also not claimed. The single
A/B is not a 10/10 reliability or one-hour soak test. New runs, new firmware changes or altered
geometry/capture need separate authorization; H1b and STT/TTS/OpenClaw integration remain blocked.

Evidence root:
`C:\Users\unknown\AppData\Local\Temp\opencode\yankivo-evidence\h1-qovf-tail-pacing-ab-20261126`;
canonical execution narrative:
[active-write queue diagnosis](../hardware/h1-active-write-queue-diagnosis-20261126.md).

## 11. H1b development preparation — host-only DSP tests, 2026-11-26

This section records a **HOST-UNIT / synthetic** increment only. It is not `SERIAL-HIL`, `ACOUSTIC`
or H1b acceptance, and it does not modify §§1–9 or the decisions in §10. No microphone, speaker, COM
port, flash write, upstream request or helper service was used. The new DSP code is compiled into the
firmware component but is **not called by any device path**, so no converted device stream exists.

### 11.1 What the host tests exercised

Seven Unity test functions in `tools/host-test/test_audio_dsp.c` were built with GCC 16.2.0
(w64devkit, `x86_64-w64-mingw32`), CMake 3.30.2, Ninja 1.12.1 and the ESP-IDF 5.4.1 Unity source,
under `-Wall -Wextra -Wpedantic -Werror`, and then run through CTest. Final result:
**7/7 Unity tests, 0 failures; CTest 1/1 passed.** `main` returns `UNITY_END()`, so a failure can no
longer be hidden by an exit status of 0.

| Area | Host observation (synthetic only) |
| --- | --- |
| FIR identity | 36 taps, symmetric, Q15 sum exactly 32768. `design_audio_dsp.py --check` reports MATCH against the deterministic SciPy `remez` design; analytic passband ripple and stopband limits are in `analytic-fir-report.json`. |
| Converter exactness | An independently written integer reference (separate ring history, explicit quotient remainders) matches byte-for-byte, including split blocks at 2/717/1 frames, decimation remainder 0 and history position 720 mod 36. |
| Passband gain | 250/1000/2000/4000 Hz land in the correct 10 Hz bins with gain +0.01/+0.08/+0.04/−0.00 dB, referenced to the nominal 0.75-of-limit input amplitude. |
| Single-slot behaviour | Slot-only 1 kHz branches give identical output to each other (+0.08 dB each), i.e. −6.02 dB relative to the equal two-slot case; no cross-slot leakage beyond the measured out-of-bin floor. |
| Stopband / alias location | 8/9/12/17/20/22 kHz tones appear at folded output bins (8000/7000/4000/1000/4000/6000 Hz) attenuated by −66.23/−59.54/−80.82/−67.98/−72.50/−58.79 dB. Out-of-bin energy is at or below −89 dB. |
| Saturation and DC | Full-scale constants give 32767 (two slots, saturated) and 16384 (one slot); alternating ±`INT32_MAX`/`INT32_MIN` input stays within S16 with the same reference result. This is representation scaling, **not** meaningful-bit calibration. |
| Bounded ring | Whole-write rejection with retained bytes, exact-capacity acceptance, wrapping write/read verified byte-by-byte, retained overrun latch, saturating `truncated_writes`/`discarded_bytes`, null-pointer rejection without phantom loss, and guarded canary bytes around an 8-byte buffer. |
| VAD timings | 1500 ms arming; PRE_ROLL for 12 frames (240 ms) then capture opens on the 13th above-gate frame as COMMAND frame 1 (260 ms speech start); 40 below-gate frames close (800 ms); 250 LISTENING frames cancel as no-speech (5000 ms) with no post-roll and no `turn_ready`; 600th command frame reaches exactly 12000 ms and sets the maximum latch; eight POSTROLL frames (160 ms) precede a one-shot `turn_ready`; cooldown totals 25 frames (500 ms) and then re-enters ARMING. |
| VAD behaviour | DC-only input does not open capture after mean removal; an interrupted 12-frame above-gate run restarts rather than continuing; a second turn clears the maximum/no-speech latches and a stale `turn_ready` does not leak. |

The stopband figures here are a synthetic digital measurement of this integer implementation. They do
not measure an analog anti-alias response, a microphone, or a real device stream, and the test's
amplitude reference is nominal, not physical full scale.

### 11.2 Ring policy now coded and tested

The ring rejects a write as a whole when it cannot fit, retains already-queued bytes, and records
`overrun`, `truncated_writes` and `discarded_bytes`. Invalid pointers or inconsistent internal
counters are rejected **without** fabricating a capacity loss. Loss counters saturate instead of
wrapping, and no call reaches `memcpy`/modulo with a zero capacity or out-of-range position. The API
remains a serialized single-producer/single-consumer contract; it is not claimed lock-free. H1b turn
integration must copy these loss values into its own result (YKV-AUD-006).

### 11.3 Toolchain, sanitizer and firmware-build limits

`YKV_HOST_SANITIZERS` defaults to ON and requires an executable link test to pass. With the available
w64devkit toolchain that check correctly failed at configure time (exit 1): the compiler accepts the
flags but the linker has no `-lasan`/`-lubsan`, and the kit's own README states ASan/TSan are unsupported.
A separate MSYS2 UCRT64 GCC attempt was also abandoned **after** `pacman` refused the transaction with
`error: Partition / too full` and installed nothing. **No ASan/UBSan run was completed, so no sanitizer
PASS is claimed**; the recorded passing run is explicitly
`-DYKV_HOST_SANITIZERS=OFF`. The normal build is not presented as a memory-safety proof. Its strength is
`-Werror` plus the explicit canary and edge-case tests above.

The ESP-IDF v5.4.1 application candidate also rebuilt successfully: `yankivo.elf` (3,302,556 bytes) and
`yankivo.bin` (244,800 bytes, 77 % partition free). Its `.bin` is byte-identical to the earlier
candidate, which is consistent with the new DSP functions being unreferenced and dropped by section
garbage collection: **the device's running path is unchanged and the DSP is not integrated**. Nothing
was flashed, and the device image remains the previously flashed `6E009398…EB64` recorded earlier in
this working log.

### 11.4 Identity and remaining H1b work

| Artifact | SHA-256 |
| --- | --- |
| `firmware/main/audio_dsp.c` (11,277 B) | `3CB4C49C85CE01FC48D3B59A330CE3D054261534971E4E2AF5271923B81AA875` |
| `firmware/main/include/audio_dsp.h` (6,636 B) | `65070D3CCBD39E07E02364B90CA05B2C4198E2213E5A49CD5B49D19708CBBFB7` |
| `tools/host-test/test_audio_dsp.c` (24,066 B) | `0CD34A6CC61A6700E8766BDA562571E8344C8812EE2A5411404C286FAAB16C65` |
| `tools/host-test/CMakeLists.txt` | `0306DD831867FC4F20E853D0DAF3629C7FFCECC77F9C8A08F40DE49D5303982D` |
| `tools/host-test/design_audio_dsp.py` | `865B4032693A8E5A0CA8A19EE405F4719919CFA36BBC8DECD9E1EC1E9CB411E9` |
| `firmware/main/CMakeLists.txt` | `5927F709B0A884BFB3F1C36D8BFAE57FF143EF5080B43D4365BC1AB32CC0B6D8` |
| `firmware/build/yankivo.bin` (not flashed) | `5EC4D7AE115C61740D92ACDD1134EA9EC9D45845B5FD2EEB83D60EDC6F2288EE` |
| `firmware/build/yankivo.elf` (not flashed) | `AA92D4C65B3C916167CC5DF80AEBD4D0513AFA13720626D606E6D7FCCC099B9B` |

Still **NOT MEASURED** for H1b and therefore still open: device-side conversion of real microphone
input with above-Nyquist host stimuli and observed alias components; sustained converted UART
transport; physical-speech VAD timing; a real over-capacity turn with flagged truncation; meaningful
S32 bit alignment; an intelligible known-token WAV; and the 12 s / 384,000-byte product-ring placement
(H2c). The operator slot convention of §10 (slot 0 = right, slot 1 = left) is used only as a label in
tooling, not as an acoustic finding. H1 remains **FAIL / OPEN** and STT/TTS/OpenClaw integration
remains blocked.

Evidence root:
`C:\Users\unknown\AppData\Local\Temp\opencode\yankivo-evidence\h1b-development-20261126`;
host procedure: [tools/host-test/README.md](../tools/host-test/README.md).
