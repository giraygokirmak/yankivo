# Corrected-assembly H1 observation record — 2026-11-26

This is a derived, cross-referenced record of measurements already executed against the
operator-reported corrected assembly. It is not a new firmware build, an electrical test or H1
closure. The authoritative requirement disposition remains **H1 FAIL / OPEN**. The original
observation-series application image has SHA-256
`AEB08F61DE427754E1C4A4682A5A3FC4FDCC24584ECCEFFFA9692DD3820C94A7`; no flash or source change
was made by that observation work. The later authorized A/B is separately identified below and its
results are not reassigned to the sixteen historical RAW captures.

## Authorization, geometry and retained limits

- The operator reported unpowered continuity checking, corrected actual-label routes, one NodeMCU
  USB 5 V/2 A input, NodeMCU VIN→HAT physical pin 2 only, pin 4 unused, and no external 5 V
  supply. A checker/model, per-route numeric result, voltage and adapter label were not supplied.
- Operator later authorized unattended use of the host speakers and microphone, including acoustic
  judgment by the assistant without a further request to listen. The operator separately reported
  audible enabled tone and no audible disabled tone for runs 14/15. These remain two distinct
  observation classes.
- Fixed centred/opposite approximately 10 cm geometry and the current system volume were retained.
  No device/wiring relocation, new power route, button, ground change or other input source was
  introduced. No calibrated SPL, voltage, resistance or electrical-safety result is claimed.
- Artifacts live under `C:\Users\unknown\AppData\Local\Temp\opencode\yankivo-evidence\`, in
  `h1-corrected-wiring-20261126`, `h1-corrected-wiring-20261126-series-01`, and
  `h1-corrected-wiring-20261126-tone-series-01`. Paths are retained below without pretending that
  the temporary files are committed source.

## Status, transport and safe reported end state

Initial `00-status-initial/report.json` observed
`audio_ready=1 tx_enabled=0 free_heap=219036 largest_free=110592`.
After audio, `13-status-after-audio/report.json` observed
`audio_ready=1 tx_enabled=0 free_heap=215428 largest_free=110592`.
A final passive-only command at `16-status-final/report.json`, after all acoustic work, observed
exactly the latter values. Initial `00-status-initial` contains an incomplete firmware-hash label;
its preserved value is `AEB08F61DE427754E1CC24584ECCEFFFA9692DD3820C94A7` (missing `4A4`).
It is a metadata defect, not a false new firmware identity. The later status, all new capture
reports, and the direct local artifact rehash use the full expected application hash. An image/file
hash still does not identify independently observed runtime content.

Sixteen corrected-assembly RAW runs each completed ten CRC-valid ordered blocks (38,400 bytes,
4,800 stereo frames) with terminal `esp_error=0`, zero host-recording overflow and closed workers.
That is real bounded transport evidence, not 48 kHz clock accuracy, intelligibility or physical
microphone acceptance.

## Speaker: positive controlled acoustic subcheck, failing software gate

Four bounded three-second device-tone operations were captured by the actual host microphone:

| Runs | Enabled software request/calls | Host acoustic observation on both channels | Original stereo WAV SHA-256 prefixes |
| --- | --- | --- | --- |
| `11-tone-enabled` / `12-tone-disabled` | 1/1 versus 0/0 | Enabled: 30 qualifying 100 ms windows, longest 3.0 s. Disabled: zero candidates. | `d3ddf6ec…936dbc` / `37f9119d…c18fd9` |
| `14-tone-enabled-listen` / `15-tone-disabled-listen` | 1/1 versus 0/0 | Repeat: enabled 30 / 3.0 s; disabled zero. Operator reported audible versus not audible. | `779b0d71…66eef1` / `cc8e5bcc…a5b0` |

Lossless per-channel S16 views were used by `h1_audio_analysis.sine_analysis`; a candidate needs
ratio >0.55 at 1 kHz, RMS >0.001 and ten contiguous 100 ms windows. The field name
`coherent_1000hz_energy_ratio` is the tool's amplitude-normalized projection, not calibrated energy
fraction, SPL or THD. Enabled repeat channel 0 has candidates from 0.3 through 3.2 s, after the
07:27:41.003786 host-recording/serial start. Exact electrical wave-edge timing was not measured.
The comparison supports a controlled AMP_ENABLE-associated acoustic response; the literal pin/level
must not be substituted for that support. **No intentional tone in the disabled capture** is not
absolute room silence and is not a measured BTL/active voltage.

Software is separately **FAIL** in all four operations: 307/307 completed writes and terminal
`esp_error=0`, but `tx_driver_message_queue_overflow_events=1`. Logs consistently record
`active_count=1 all_count=2 first_event=308 stage=4 last_word=01020304`, one marker and three final
zero events. Software `DRIVER_OR_GPIO_ERROR` therefore prevents an integrated
`YKV-HW-008`/`YKV-AUD-004` PASS despite useful acoustic evidence.
`tone-analysis-summary-v2.json` SHA-256 at closeout is
`1710b827fd1906cab502f5ea9095f3bd3bc5e8cf07abe5824c46937e36dabda2`.
Intermediate derived-summary SHA-256 labels (`978560ce…`, `8dc9dc64…`) are superseded only by
late disposition annotations and sha/stream index notes, not measurement changes. Source WAVs, run
reports and RAW files retain their identities. The new fields describe the observed enabled/disabled
comparison rather than absolute silence or electrical voltage.

## Microphone: the two speech and tone intervention series

The ten-run repeated-speech series has `analysis-v1.json` in
`h1-corrected-wiring-20261126-series-01`. All ten transport records passed, but device DC-free
slot RMS stays around 0.0053 and high exploratory Pearson values also occur in controls. No
known-token intelligibility, isolated physical microphone response, map or alignment is established.
Those historic speech failures cannot be rewritten using later tone measurements.

A separate, non-overwriting six-run deterministic host-tone series used source WAVE
`mic-stimulus-1khz-50pct-22050-mono.wav`, SHA-256
`0daccd923c5093016d16a1eb5b0250393b561a393d7b662764e3b04996a88166`, with quiet/both-gain-0.30/
host-left-0.80/host-right-0.80/both-gain-0.30-repeat/quiet conditions. Geometry and system volume
were retained. Runs `01`–`06` respectively have raw hashes `9cd61cbf…aebf1c1`,
`cf573624…99894b`, `8865a7f3…c57b2a`, `146d11df…ddfa3965`, `8dd74c0f…21c4fc7d`, and
`2095b5dc…44e77`. `analysis-v1.json` SHA-256 is
`a4a2c024ce3ccd21db0aac48073f886c49d39b63dd82089e329ab6e03f72f113` and
`device-tone-spectral-v1.json` SHA-256 is
`323ef873de1743df8200ddb1a94203981bc46bfd87f831cc0291624b3aa51dc0`.

Whole-capture mean-removed projection at 1 kHz, using complex basis
`E=Σ(x−mean(x))exp(−j2πfn/48000)` and amplitude `A=|E|/N`, as a literal
int32/2^31 fraction, is `1.73e-5…3.62e-5` in quiet runs and `0.002764…0.004665` in stimulus runs.
This is a strong **stimulus-associated raw digital response**, not yet proof of which physical path
produced it. A second readonly review computed per-10 ms windows over original raw: quiet 1 kHz
fractions `0.00027–0.01097`, compared with `0.8984–0.9998` during the final 30 ms of every stimulus
run. It also found near-identical first-60 ms within-slot correlation (≥0.99985 between quiet and
tone runs), so common startup/background content, electrical coupling or acoustic pickup are not
separated. This uncalibrated stimulus association is no diagnosis.
`verify_tone_patterns.py` independently recomputed all 8 quiet–tone pairs and saved
`independent-raw-tone-crosscheck-v2.json`, SHA-256
`757f122e9ddbfba639e1f2d67f3a82d0eed8c9b15d3fb98f029415e7e5e571f5`.
It removes each 10 ms window's own DC. First-60 ms correlations are 0.9998908315 or larger;
whole-capture quiet/tone correlations fall to about 0.3123–0.6688. Derived v1 used the wrong mean
removal for these window comparisons and is retained only as withdrawn method history, not used
for numbers. No latent clock correction or physical interpretation is inferred from those figures.

Host-left versus host-right changes both slots in the same sense rather than showing independent
physical routing. Neutral names `slot 0`, `slot 1`, `MIC-A` and `MIC-B` remain. Under the unchanged
fixed opposite geometry, no physical microphone map is claimed, and neither channel is renamed.

All 57,600 raw words in this six-run series were independently reviewed: low nine bits are only
`0x000` or `0x1ff`, equivalent to `x mod 512` 0 or 511 after signed representation. A nonzero
magnitude's trailing-zero histogram and unique-value grid were inspected. **Neither I2S-standard
labelling, RMS/correlation nor this pattern alone proves 8-bit or 9-bit meaningful PCM alignment,
23-bit real sensor resolution or ASR suitability.** The earlier proposed fixed `>>8` view is
withdrawn. No shift, filter or selected alignment is accepted. Original RAW remains unchanged.

A local open-model diagnostic attempted transcription only of short tone/quiet windows, not a
known spoken utterance. Its arrays were supplied as float32 at the inferred model rate without an
explicit rate conversion from the nominal 48 kHz frames. Its empty transcripts and exploratory WAVs
are consequently **procedure-limited, not evidence of intelligibility or lack thereof**. Product
STT/TTS/OpenClaw was not contacted and no transcript is invented. The preserved probe JSON has
SHA-256 `18c5b294c38fd110a8aac544caab43f43080b20b7d004442c76914c13e3fd0d2`.
`tools/h1_local_speech_audit.py` is now preparation-only: requires an explicit exploratory shift
and S16 bounds, labels its domain unaccepted, and does not invoke ASR. Its tool-domain smoke
observation is not microphone evidence.

The A/B queue diagnosis and execution result are in
[active-write queue diagnosis](h1-active-write-queue-diagnosis-20261126.md). The subsequently
authorized image has zero active-write events in both new runs and retains a non-active zero-tail
queue event. Neither that observation nor the host tone establishes a physical underrun/voltage or
a microphone pass; it does not rewrite this record's original four failing counter observations.

## Preservation and audit

`closeout-integrity-v2.json` indexes 233 evidence files with their JSON/artifact identities,
including all 16 successful raw transport operations; SHA-256
`410f7f80f8238cfb3a699b4884b6312a7f4d8c57fe4519994aa621e51e31cf40`. It is a readonly-derived
manifest, not physical proof. The generation script incorporates the final late tone annotations.
Baseline `requirements-v1.4.md` and the 88-row matrix retain all 88 unique IDs, verbatim statements
and no missing/extra rows; 32 local documentation links passed. Host Python 3.12 with NumPy 2.5.3
and sounddevice 0.5.5 was used for field acquisition/analysis; tools and JSON validated. The
retained firmware application file was rehashed at closeout to its original full value. No
firmware write, repository commit or configuration rewrite was made by the evidence closure.

The left-side partial inspection was updated to separate the completed new bounded runs from the
historical series; it must not be read as a broader future authorization.

## Remaining work and explicit nonauthorization

1. Keep the original image's four active-write FAILs intact. The subsequently authorized A/B image
   `D1B03A99...CBCBCD` now passes the bounded active-write subcheck in one enabled/disabled pair;
   all_count=1 later zero-tail idle events remain explicit. This does not prove physical underruns,
   relax the prior counter or repeat unauthorized reliability testing. See the linked execution
   record above for exact measured results and source-reconstruction limits.
2. Record an intelligible known-token physical microphone WAV with honest provenance and a
   separately authorized procedure that distinguishes physical pickup from common coupling.
   A subsequent source/microphone targeting procedure needs approval because the fixed position was
   not changed in this work. The 100 ms H1 capture window has not held a complete utterance.
3. Verify per-microphone independent response/slot association and observed sample alignment from
   source-known digital patterns and physical evidence; do not select a shift by scale/correlation.
4. H0 remains PARTIAL for exact board/HAT revision, LED GPIO/polarity or verified controllable-LED
   absence, removable trigger/state records and unresolved documentation/power-supply details.
5. H1b DSP and real STT/TTS/OpenClaw remain blocked. No credentials, identities, backend bridge,
   database, helper runtime or new upstream configuration were added.
