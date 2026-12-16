# H0 physical-inspection record

**Status: CLOSED — operator confirmed H0 closed on 2026-12-16.**
The operator confirmed the corrected wiring and reported power arrangement without requiring
further H0 inspection. The historical PARTIAL record and open LED/H1-trigger notes below are
retained as history and are not rewritten into measured evidence.

BTL and the microphone-board service cable are later OPERATOR-CONFIRMED; LED identity and exact
board revision remain **NOT VERIFIED**. End-to-end photographic wiring coverage was not supplied.
On 2026-11-26 the operator disclosed that the earlier wiring used a completely wrong pinout image;
the earlier apparent-correct/general pin review and USB-only/no-VIN observation are superseded for
the current assembly. The operator reports correcting the seven routes while unpowered and separately
reports a single NodeMCU USB 5 V/2 A supply with NodeMCU VIN/5 V connected to HAT physical pin 2.
The 2026-11-25 operator message supplies top-view reference images of the Voice HAT, its separate
two-microphone board, and an ESP32-WROOM-32 carrier. Those remain historical identity observations,
not proof of the corrected wiring, electrical state, or acoustic function.

This form is completed by a person inspecting the actual assembly, not inferred from firmware,
GPIO readback, serial counters or an expected schematic. Photographs and identifying markings are
supporting observations, not electrical measurements. Do not expose people, credentials, network
configuration or other private material in photographs or in this record.

## Required safety conditions

- Disconnect both USB and every external VIN/5 V source before inspection or any wiring change.
- Complete all wiring work with the device unpowered. Obtain operator approval before reconnecting power.
- Select **exactly one** power source for the subsequent test: USB **or** regulated external 5 V.
  Never use both. If an external supply is used, connect it to HAT physical pin 2 **or** 4, not both.
- Do not apply 5 V to a GPIO or the 3.3 V rail.
- `SPKR_L-` is a BTL output and must **never** connect to ground. Check both speaker wires.
- Do not press BOOT or change any connection merely to complete this form.
- DMM/continuity/resistance and loaded-voltage measurements are sponsor-waived. Do not replace visual
  verification with an assumed voltage/resistance or claim that the waiver proves electrical safety.

## Inspector record

| Field | Actual observation (fill after inspection) |
| --- | --- |
| Observation UTC date | 2026-11-26 correction report; earlier identity/geometry observations dated 2026-11-25; inspection times NOT RECORDED |
| Inspector/operator | Project operator; personal identifier NOT RECORDED |
| Image references | Historical HAT/microphone/carrier observations: `h0-operator-image-review.json`; original bytes/hash NOT AVAILABLE. Separate generic illustrations: [references/README.md](references/README.md), with preserved bytes, SHA-256 and provenance limits; neither set is end-to-end wiring coverage |
| Post-correction record | [h0-wiring-correction-20261126.json](h0-wiring-correction-20261126.json) — operator statements, retained unknowns and next power-inspection boundary |
| ESP32-WROOM module top marking | OPERATOR-OBSERVED — ESP32-WROOM-32 in supplied top-view image |
| NodeMCU-32S carrier revision | OPERATOR-SUPPLIED; exact board-revision marking NOT VERIFIED |
| Voice HAT board top marking | OPERATOR-OBSERVED — `Voice HAT` and 40-pin header visible; explicit V1 revision not established |
| Two physical microphone regions | OPERATOR-OBSERVED — left/right regions on the separate microphone-board image; slot mapping NOT VERIFIED |
| Speaker model, rating and enclosure/mounting | NOT RECORDED |
| USB-UART adapter and cable arrangement | NOT RECORDED |
| All wiring performed while unpowered? | CORRECTIONS AND SUBSEQUENT POWER-OFF CONTINUITY CROSS-CHECK EXPLICITLY OPERATOR-REPORTED 2026-11-26; earlier installation confirmed 2026-11-25. Checker/model/settings, numeric resistance and individually listed per-route readings NOT RECORDED |
| Current power-source choice | OPERATOR-REPORTED 2026-11-26 — one NodeMCU USB 5 V/2 A supply; no external 5 V source; NodeMCU VIN/5 V to HAT pin 2 only, pin 4 unused. Earlier USB-only/no-VIN observation applies to the historic assembly only. Passive final status reported `tx_enabled=0`, not unplugged/voltage |
| External supply manufacturer/model, regulated 5 V and ≥3 A label | NOT RECORDED; not established whether HW-005 applies to the reported USB-adapter/VIN route. Do not infer a regulated/adequate 5 V result from the reported 2 A rating |
| DMM measurement evidence | NOT MEASURED — sponsor waiver. An unpowered continuity-checker control without instrument/numeric record is a separate limited operator observation |

**Authorized corrected-assembly execution addendum (2026-11-26):** the operator explicitly
permitted bounded real serial commands and unattended assistant use of host microphone/speakers.
The separate [measurement record](h1-corrected-assembly-observations-20261126.md) documents
two STATUS responses, sixteen bounded device RAW runs, four three-second tone operations and
independent host WAVs. These are new real measurements, not inherited from the historical assembly.
Enabled/disabled acoustics and correlational digit response are separately labelled; full H1 and
its software queue gate are not closed. The fixed geometry, existing system volume, wiring and
reported power arrangement were retained. `16-status-final` reports
`audio_ready=1 tx_enabled=0 free_heap=215428 largest_free=110592`; no further audio operation was
started following this passive end-state check, and no flash/power/wiring operation occurred.

Do not copy the target identity into the observation columns unless it was actually observed.
Record a conflict, inaccessible marking or uncertainty explicitly instead of guessing.

## Unpowered visual wiring checklist

**Superseded operator review and current wiring report (2026-11-26):** the operator disclosed that
earlier connections were based on a completely wrong pinout image. The historical apparently-correct
review is therefore **WITHDRAWN**, including its use for any physical pass. The operator subsequently
reported correcting the routes while unpowered, individually tracing all seven required paths from
NodeMCU silkscreen labels to HAT physical positions, and observing an installed microphone service
cable, direct separate BTL speaker terminals, and no loose conductor/visible short. Those direct
route observations remain unpowered visual evidence only, not electrical, signal or acoustic proof.
See [reference-image limitations](references/README.md).

The operator separately reports changing the power route from USB-only to a single USB 5 V/2 A
supply at the NodeMCU USB input, with NodeMCU VIN/5 V routed to **HAT physical pin 2 only**. The
previous no-VIN-route record no longer describes the present arrangement, but this report supplies
no additional supply or measured voltage/current capability. Prior capture/tone results belong to
the historic assembly and are not reassigned to this power/wiring revision. The operator later
explicitly approved bounded STATUS/100 ms capture/3 s tone/host play-and-record diagnostics on this
arrangement; see [the separate measurement record](h1-corrected-assembly-observations-20261126.md).
Those real commands ran without rewiring or a tool-triggered power change; their actual new,
non-overwritten artifacts must be used instead of historical PCM/WAVs.

The operator rechecked the firmware pin assignments against the physical setup on 2026-11-25 and
reported all as appearing correct at that time; the operator's disclosed wrong-reference root cause
withdraws this review. The table preserves that historical status separately from the post-correction
trace; no supplied generic illustration shows an actual routed wire.

| Planned route | 2026-11-25 superseded review | 2026-11-26 post-correction operator observation |
| --- | --- | --- |
| GPIO26 ↔ HAT pin 12, BCLK | WITHDRAWN — wrong reference image | TRACED CORRECT — unpowered visual statement; limited continuity-checker control reported, no numeric result or route photograph |
| GPIO25 ↔ HAT pin 35, LRCLK / WS | WITHDRAWN — wrong reference image | TRACED CORRECT — unpowered visual statement; no route photograph/electrical test |
| GPIO22 ↔ HAT pin 40, DOUT to amplifier | WITHDRAWN — wrong reference image | TRACED CORRECT — unpowered visual statement; no route photograph/electrical test |
| GPIO34 ↔ HAT pin 38, DIN from microphone | WITHDRAWN — wrong reference image | TRACED CORRECT — unpowered visual statement; no route photograph/electrical test |
| GPIO27 ↔ HAT pin 36, AMP_ENABLE | WITHDRAWN — wrong reference image | TRACED CORRECT — unpowered visual statement; active level/function UNKNOWN |
| 3V3 ↔ HAT pin 17 | WITHDRAWN — wrong reference image | TRACED CORRECT — unpowered visual statement; no voltage measurement |
| GND ↔ HAT pin 6 | WITHDRAWN — wrong reference image | TRACED CORRECT — unpowered visual statement; limited unpowered continuity-checker report, no DMM/voltage |
| Reported power route | USB only/no VIN — historical, superseded | REPORTED single USB 5 V/2 A input; no external 5 V; VIN→pin 2 only, pin 4 unused. Unpowered continuity cross-check explicitly reported. No numeric voltage/current/adapter label evidence |
| `SPKR_L+` connected to one amplifier BTL output/speaker terminal | OPERATOR-CONFIRMED | REOBSERVED after correction; no electrical/acoustic claim |
| `SPKR_L-` connected only to the other BTL output/speaker terminal, never GND | OPERATOR-CONFIRMED | REOBSERVED after correction; no electrical/acoustic claim |
| No accidental bridge, loose conductor or 5 V to GPIO/3V3 route visible | WITHDRAWN general review | REOBSERVED no loose conductor/visible short; no full assembly photo or measurement |
| Microphone board ↔ HAT service cable | OPERATOR-CONFIRMED INSTALLED | REOBSERVED installed; I2S slot/acoustic mapping UNKNOWN |

The operator's post-correction trace does not establish end-to-end photographic coverage for each
individual route. It does not prove active level, clock format, sample alignment or acoustic response.
For the corrected assembly, the operator later explicitly confirmed that no second independent
5 V/VIN supply was connected and reported an unpowered continuity cross-check of the new wiring.
No numeric resistance, instrument identity or voltage exists. The single-source installation-choice
documentary record is supported; electrical capability and HW-005 label/applicability remain open.
Those observations and the subsequent explicit bounded-diagnostic authorization were the basis for
the runs in [corrected-assembly observations](h1-corrected-assembly-observations-20261126.md).
Do not extend them to further hardware changes, new locations or firmware flashing without explicit
approval. Actual AMP_ENABLE pin/logic association has a controlled acoustic comparison on the new
assembly, but no electrical-level measurement.

`pin36_resistance_ohm`: **NOT MEASURED (sponsor waiver).**  
`rail_resistance_ohm`: **NOT MEASURED (sponsor waiver).**  
`loaded_voltage`: **NOT MEASURED (sponsor waiver).**

## Physical microphone and LED identification

Assign neutral physical identifiers such as `MIC-A` and `MIC-B` from the actual V1 assembly and
mark them on a photograph. Do not map either identifier to I2S slot 0/1 until separate response
experiments establish that mapping.

| Field | Actual observation |
| --- | --- |
| Microphone-board service cable | OPERATOR-CONFIRMED INSTALLED on 2026-11-25; REOBSERVED after 2026-11-26 correction; I2S slot mapping still NOT VERIFIED |
| Two visible microphone regions | Two microphone regions are visible near board ends in the reference image; I2S slot mapping is NOT VERIFIED |
| Physical target identifiers | `MIC-A = board end labelled Left`; `MIC-B = board end labelled Right`. These labels do not assume laptop orientation |
| Actual test geometry | Device directly opposite the centred laptop, approximately 10 cm; host speakers and device microphones face one another, centred/aligned by operator observation |
| Differential-position feasibility | NOT FEASIBLE beyond the above; operator permits controlled level/host-output-channel interventions instead |
| Onboard LED location, colour and visible behaviour | NOT VERIFIED |
| Software-controllable LED GPIO and active level, after actual observation | NOT VERIFIED |
| Or: only a non-controllable power LED exists | NOT VERIFIED |

LED GPIO, polarity and controllability must not be assigned from an assumed NodeMCU revision.
Normally powered LED observation is distinct from running a microphone or tone operation and does
not by itself satisfy `YKV-UI-001`/`YKV-UI-007`.

## Consent boundary and next experiments

An operator must explicitly approve the completed safe inspection and the selected single power
source before device power is reconnected. If any wiring or power-source change is necessary, stop
and obtain operator approval for that exact change. No physical button press is part of this form.

Retain the device directly opposite the centred laptop at approximately 10 cm, with both
microphones facing the laptop speakers. Do not move cables, the device or the host within or
between runs. Under the operator's authorization to replace position targeting with controlled
level/channel interventions, executed: quiet control, two repeats each of digital-gain 0.08/0.30/0.80
to both host output channels, then 0.80 to host-left only and host-right only, then a final quiet
control. These ten runs completed on 2026-11-25 without a firmware rewrite or a tool-initiated host
system-volume change. Artifacts are retained in a separate `h1-fixed-geometry-20261125-01` evidence
directory. Each finite speech playback was three seconds, with a 100 ms bounded device capture.
Both host-reference input channels and new, non-overwritten artifacts were saved. A later explicit
operator question recorded `NOT RECORDED`: no reliable retrospective run-level audible observation
is claimed for low/medium/high or host-left/right. No intentional stimulus is claimed for either
quiet control; label this an unresolved audibility observation rather than reported silence.
**Execution completion is not an acoustic pass.** Any new run requires separate explicit start
authorization.

Host output-channel `left`/`right` is deliberately not assumed to match the microphone-board
`Left`/`Right`: opposite-facing arrangements can interchange directions. Raw level responses and
host-channel differential evidence are exploratory. Reproducible level dependence, timing,
operator audible observation and justified listening/mapping analysis are required before claiming
per-microphone response or intelligibility. No RMS threshold, correlation, histogram or successful
write can select a bit shift. Speaker enable/disable acoustics must independently demonstrate the
actual AMP_ENABLE active level; a serial log alone cannot do so. **Historical-series boundary:** the
completed runs retained the then-reported USB-only/no-VIN power, BTL speaker and service cable; no
rewiring, connector change, host-volume change, microphone pressure or physical button press occurred.
The 2026-11-26 corrected signal/wiring and reported VIN-to-pin-2 route are a new assembly revision.
Its separate operator power-inspection statement and explicit bounded-command/host-audio approval
were completed before its new real experiments (see the addendum and linked separate record).
They do not authorize any further experiment outside those completed operations, including a
firmware rewrite, different position, longer capture or changed electrical arrangement.
