# Yankivo Phase 1 Requirements Traceability

## 1. Matrix status and authority

This matrix traces **all 87 active requirement IDs** in the sponsor-approved 2026-11-26
[requirements v1.5](requirements-v1.4.md) one-for-one. The baseline filename is retained for links,
not as a version claim. The computed family count is HW 8 + UI 7 + PRV 9 + NET 5 + CFG 5 + SEC 6 +
AUD 8 + STT 8 + TTS 9 + LLM 9 + WAKE 7 + SYS 6 = **87**. `YKV-LLM001`..`009` deliberately have no
hyphen between family and number, preserving the newly specified ID spelling. All ten `YKV-OC-*`
entries are retired (section 2.4), not aliases and not additional active rows. The final scripted
audit must confirm 87 baseline IDs and 87 unique matrix rows with no missing/extra/duplicate IDs.
The CFG rules have no explicit baseline phase column except the new LLM009 configuration-integrity
row. The matrix does not collapse historical entries into broader rows or reintroduce server/Protocol-A
or retired gateway design.

> **CURRENT PRODUCT DISPOSITION — PHYSICAL ACCEPTANCE (2026-12-25).** The end user accepted the
> physical product as working end to end at source baseline `da5d51d`. Real product STT/turn/LLM/TTS,
> OpenClaw `/v1/chat/completions`, physical wake detection/listening (current WakeNet10 “Alexa” live acoustic wake/flow verified 2026-12-30; historical WakeNet9s “Hi, Jason”), runtime,
> configuration/credential persistence and backup/restore are **COMPLETE / ACCEPTED**. The sole
> open product-risk follow-up is plaintext credential storage in NVS. See
> [product acceptance](product-acceptance.md).
>
> **No main runtime or provider credential test existed only at the original matrix snapshot.**
> All unqualified `BLOCKED`, `NOT EXECUTED`, `NOT MEASURED`, absent-runtime/model/credential and
> `No OpenClaw` statements below are **dated planning/evidence snapshots**, not a current backlog.
> They are preserved instead of being rewritten into fabricated test passes. The explicit physical
> acceptance above supersedes their use as current readiness statements; no numeric metric missing
> from the operator's report is assigned an invented value.

`requirements-v1.4.md` is the authority for requirement text, phase and gate scope. The
[test plan](test-plan.md) supplies procedures and evidence classes. Where an older test-plan label
conflicts with the v1.5 gate scope, the requirement wins and the mapping is recorded in section 2.
Requirement statements below preserve the **original** v1.5 rows; where the approved current
baseline differs (OpenClaw `user`, WakeNet9s/WakeNet10 or accepted production behavior), the implementation
baseline and final acceptance govern. The table does not modify hardware or falsify requirement-version
history. Statuses and linked host instrumentation record the separately authorized firmware A/B
and its unchanged acceptance tooling; this document itself makes no device or firmware change.
Statuses describe supplied execution dispositions and documentary records;
`NOT EXECUTED`, `BLOCKED`, and `FAIL` are not new hardware runs performed for this task.

Status vocabulary used below:

| Status | Meaning |
| --- | --- |
| **PASS** | The requirement's acceptance criterion is met by evidence of the required class. |
| **FAIL** | A required run produced a failing result, or the acceptance path is currently blocked by such a failure. |
| **PARTIAL** | At its historical date, a named subcheck passed but the acceptance criterion was not met. |
| **BLOCKED** | At its historical date, an unavailable prerequisite prevented execution. |
| **NOT EXECUTED** | No run existed at the stated historical evidence date. |
| **ACCEPTED RISK** | A sponsor-approved risk decision is documented. It is not a functional pass. |

No product-wide pass was claimed in this original matrix. The product-wide **operator physical
acceptance of 2026-12-25** is now explicitly recorded in section 1 above, not inferred from this
historical table. Current real-device H1 observations and their artifact identities
are recorded in section 6 and [h1-evidence-summary.md](h1-evidence-summary.md). Historical image `AEB08F61DE427754E1C4A4682A5A3FC4FDCC24584ECCEFFFA9692DD3820C94A7` supplies
bounded serial capture, paired tone and acoustic-run evidence with a failing full-write counter. The
subsequently authorized image `D1B03A99566579A97641D41FC9B20F219CEBEAE21456BEA55022644306CBCBCD`
passes that software subcheck in one enabled/disabled pair, while H1 remains open. Historical
`EF/0D` and watchdog observations are not silently reclassified as recurring failures of this image.
Every unqualified measurement remains **NOT MEASURED**.

## 2. Gate-scope reconciliation

### 2.1 Authoritative gate scope

The v1.5 gate table is authoritative:

| Gate | Authoritative scope | Matrix treatment |
| --- | --- | --- |
| H0 | Board/HAT identity, unpowered wiring, pin map, LED verification, power-source choice | No connectivity, audio or electrical pass is implied. |
| H1 | Raw I2S microphone capture to WAV, 1 kHz amplifier tone, AMP_ENABLE behaviour | Serial record integrity is not physical microphone or speaker evidence. |
| H1b | 48 kHz stereo 32-bit to 16 kHz mono s16le, filtering, VAD timing, ring overflow policy | Separate from H1; cannot be closed by the H1 ten-block transport result. |
| H2a | AP triggers, captive portal, network selection, persistence, AP close, mDNS portal, BOOT reset, STA backoff with no AP reopen | Includes STA/mDNS/portal/BOOT30 behaviours even where legacy test IDs carry an `H2B-` prefix. |
| H2b | SNTP, CA validation for the three upstreams, secret-free logs | TLS/time/log privacy only. It does **not** own STA, mDNS, portal settings or BOOT30. |
| H2c | Ring capacity/placement, sequential TLS, chunked TTS playback, wake arena estimate, heap floor | Memory feasibility only. Downstream mocks may support pre-H4 product exercises, but are not real-service or H4 acceptance evidence. |
| H3 | Direct `/v1` STT, multipart/`Content-Length`, error mapping, empty transcript, WER | STT only. Real TTS/LLM service checks are H4-phase evidence. |
| H3b | Ready English wake model; current implementation selection is ESP-SR WakeNet10 `wn10_alexa` “Alexa” (historical WakeNet9s `wn9s_hijason`) | Supersedes the old microWakeWord candidate; source/notice and historical WakeNet9s physical detection accepted. WakeNet10 model validation and creation pass on the S3 N16R8 build; live acoustic “Alexa” wake detection and the wake-tone/STT/LLM/TTS flow passed on 2026-12-30 (see traceability increment below). |
| H4 | Wake/trigger through capture, STT, LLM, TTS, playback, cancel, no-speech, LED states | Includes real TTS and LLM service contracts. |
| H5 | One-hour soak, Wi-Fi loss, provider 429/5xx/timeout, upstream restart, memory trend | Original resilience procedure; current external OpenClaw HTTP upstream is distinct from the retired `oc.*` Gateway-agent contract. |

Legacy test IDs are retained where they already exist for continuity, but prefix alone does not
assign a requirement phase. In particular:

- `H2B-MDNS-*`, `H2B-PORTAL-*`, `H2B-NVS-REBOOT`, `H2B-ROAM-LOSS`, `H2B-NO-FALLBACK`,
  `H2B-BOOT30`, `H2B-NO-REVOKE` and `H2B-LED-001` are **H2a**-phase tests under v1.5.
- `H2C-STT/TTS-MOCK-001` are legacy development fixtures outside **H2c**; H2c closure needs
  `H2C-MEM-001`. Re-indexed as `DEV-STT/TTS-MOCK-001`, they can satisfy mock-specific H3/H4
  criteria but never replace real-upstream acceptance. Retired `H2C-GW-MOCK-001` is history only;
  new `DEV-LLM-MOCK-001` is separately NOT EXECUTED.
- `H3-TTS-REAL`, `H3-TTS-SPEAKER` and `H3-CONTRACT-CHAIN` are **H4**-phase evidence under v1.5
  and do not close H3. `H3-GW-REAL` is a retired indexing label only; its separate successor
  `H4-LLM-REAL-001` is BLOCKED and no gateway pass exists.

### 2.2 AP after a failed configuration attempt — reconciled boundary

The requirements and the inherited test-plan wording use different boundaries:

- `YKV-PRV-001(b)` says AP mode opens when the last configuration attempt was unsuccessful.
- `YKV-PRV-007` says a failed join keeps the device in AP mode for retry.
- `YKV-PRV-001` also says a normal boot with valid config never opens AP.
- `YKV-NET-003` says missing Wi-Fi after setup causes STA backoff and **no** AP reopen.
- The inherited test-plan decision said that, once configuration exists, Wi-Fi/upstream/reboot
  failures must not reopen AP, and only BOOT30 re-enters provisioning.

This matrix uses the following explicit reading so that the requirement text is not silently
weakened:

1. **No valid configuration yet (initial provisioning):** a failed join or unsuccessful save
   leaves/reopens the AP and portal for retry. This is `PRV-001(b)`/`PRV-007` and is tested by
   `H2A-AP-RETRY-001` and `H2A-SAVE-NEG`.
2. **Valid configuration exists, post-setup settings write fails:** the previous valid config is
   retained (`CFG-003`) and AP opens for configuration retry under `PRV-001(b)`. The settings are
   not partially applied; opening AP does not erase the preserved configuration.
3. **Valid configuration exists, runtime Wi-Fi/upstream/TLS/reboot failure:** STA retries with
   backoff and no AP. Only BOOT30 re-enters provisioning (`NET-003`, `PRV-001`, `UI-004`–`006`).

A successful configuration write clears the remembered failure. Restricting AP retry to initial
provisioning would narrow the literal `PRV-001(b)` rule; any change to its scope requires
sponsor-approved change control under v1.5 section 12.

### 2.3 Scope reconciliation and test development order

The test procedures deliberately add setup and diagnostic work beyond the minimum v1.5 gate
scope. These additions do **not** silently change requirement phase ownership:

- `H2A-MDNS-AP-001` combines the authoritative two-device STA collision test with explicitly
  optional AP-time observation. The optional observation is not an H2a exit criterion.
- STT transport measurements over development UART/network fixtures support the H3 implementation;
  they do not replace real `/audio/transcriptions` evidence or convert H3 into an audio-transport
  gate.
- H2b/H2c may use controlled development clients, PKI and downstream TTS/LLM mocks to prepare
  product memory and security paths before H4. Such development is pre-H4 setup only. TTS and
  LLM real-service acceptance, their H4 end-to-end criteria, and physical TTS playback remain
  H4-owned.
- H2c requires a documented wake-arena **estimate** before H4. `YKV-WAKE-001`–`005` still own model
  selection and H3b measurements. If the selected model's actual arena invalidates that estimate,
  H2c cannot remain closed without a revised memory report.
- H2b's live-turn log audit and H2c's representative product exercises are setup evidence for
  those gates, even if the same run also supports later H3/H4 checks. No setup run closes an H4
  direct-service requirement by implication. H2a, H2b and H2c close before H4 as required by §9.

The old `H2B-*` network IDs, surviving STT/TTS `H2C-*` mock IDs, and H3-prefixed real TTS IDs are retained as
aliases for continuity only. The row's v1.5 phase and the test-plan alias table, not its prefix,
determine ownership. Any stronger gate interpretation requires explicit change control under §12.

### 2.4 Retired v1.4 OpenClaw requirements — current channel is a different implementation

The original v1.5 matrix had no OpenClaw channel. The **old `oc.*` Gateway-agent contract** remains
retired contractual history only: its conversation identity, session-header and gateway-memory/tool
requirements were not renamed into new passes. A later approved and physically accepted integration
uses OpenClaw's ordinary `/v1/chat/completions` API with configured model/messages and optional
`user`. It is a generic firmware HTTP client, not a bundled Gateway or revived legacy schema.
These ten IDs remain **RETIRED**, outside the 87 active IDs, and their former planned/blocked states
are not evidence for the new channel. Current acceptance is in the separate 2026-12-25 record.

| Retired ID | Retired subject | New design relationship — NOT an alias/equality/test pass |
|---|---|---|
| YKV-OC-001 | Direct gateway `/chat/completions` using `oc.base_url` | Superseded by new direct-LLM hostname/auth semantics under LLM001 and independent schema-4 configuration. |
| YKV-OC-002 | Bounded non-streaming gateway JSON | Superseded by LLM002 with budget-derived request sizing, the 16 KiB mechanical response cap and strict content-shape rejection. |
| YKV-OC-003 | Configured agent as outbound `model` | Retired; LLM003 instead uses exact `llm.model_id` and prohibits agent/chat identity. |
| YKV-OC-004 | Stable `oc.conv_id` gateway conversation identity | **Explicitly retired**; no conversation ID exists. New LLM006/LLM008 prohibit it. |
| YKV-OC-005 | `x-openclaw-model` and session-key header absence | **Explicitly retired, not renamed as header translation**. New LLM001/LLM009 independently specify retained Authorization and strict per-service input. |
| YKV-OC-006 | Tool directives could be treated as text or rejected | Superseded by LLM004: tool-related replies must be rejected, never forwarded as answer text. |
| YKV-OC-007 | Cancel gateway socket without second request | New LLM005 separately specifies direct-LLM cancellation and resource release; no result carries over. |
| YKV-OC-008 | Transcript-only gateway request | Superseded by LLM006's exactly-one-current-user-message envelope and no foreign configuration. |
| YKV-OC-009 | Gateway failure recovery | Superseded by LLM007 direct-LLM timeout/error/validation recovery. |
| YKV-OC-010 | No device history; optional gateway-owned context | Superseded by LLM008: stateless each turn, with no remote-context claim or gateway memory. |

Legacy planned test names `DEV-GW-MOCK-001`, `H4-GW-REAL-001`, `H2C-GW-MOCK-001`,
`H3-GW-REAL` and `H4-OC-HISTORY-001` are also retired. The new tests are
`DEV-LLM-MOCK-001`, `H4-LLM-REAL-001` and `H4-LLM-STATELESS-001`; earlier H2C/H3 real/mock prefixes
remain aliases for indexing only. **None of the old or renamed LLM tests was executed. Renames are
not test passes and supply no compatibility evidence.**

## 3. Requirement-to-test matrix (87 IDs) — historical planning snapshot

This table preserves the original row-level plan and early observations. It is not the current
product activity tracker. Later real-device increments and the 2026-12-25 final acceptance supersede
the initial blocked/unexecuted channel statuses. Original failures and partial observations retain
their original meaning; they are not relabelled as measured laboratory passes.

| Requirement | Authoritative requirement statement | Phase | Planned test IDs | Required acceptance evidence | Class | Status | Recorded / pending evidence |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **YKV-HW-001** | Target hardware is exactly ESP32-WROOM on NodeMCU-32S with Google AIY Voice HAT **V1** (40-pin). | H0 | H0-CONTRACT-001; H0-POWER-001 | Build and test log names the board and HAT revision; no V2/Bonnet assumption appears in code or docs. | DOCUMENT | **PARTIAL — operator image review** | 2026-11-25 top-view images show `Voice HAT`, a separate left/right microphone board, and an ESP32-WROOM-32 carrier. Operator supplies the target identity and a pin-review statement. Exact NodeMCU-32S and explicit HAT V1 revision labels are not established; no full build/test identity record. |
| **YKV-HW-002** | Pin mapping used is: BCLK GPIO26, LRCLK GPIO25, DOUT GPIO22, DIN GPIO34, AMP_ENABLE GPIO27; HAT physical pins 12/35/40/38/36; 3V3 pin 17; 5 V pin 2 or 4; GND pin 6. | H0 | H0-POWER-001; pin-constant review | Firmware pin constants match this list; a wiring checklist is filled in and dated. | DOCUMENT; SERIAL-HIL review | **PARTIAL — corrected operator pin/continuity report** | On 2026-11-26 the operator disclosed wrong-pinout-based earlier wiring, withdrew the 2026-11-25 apparent-correct review, reported corrections while unpowered, traced all routes from actual labels and reported continuity-checker control. Full mapping is subsequently associated with a real 3.0 s enabled acoustic burst; this is limited functional support, not full circuit proof. Firmware constants still match. No per-route resistance list or end-to-end photographs exist; physical microphone mapping and alignment remain independent open questions. |
| **YKV-HW-003** | `SPKR_L-` is never connected to GND. | H0 | H0-POWER-001 | Visual wiring check recorded; checklist item signed. | DOCUMENT | **PASS (operator visual observation)** | Operator explicitly confirms on 2026-11-25 that `SPKR_L-` is not connected to GND and both speaker terminals connect directly to the amplifier's BTL outputs. Recorded in `hardware/h0-physical-inspection.md`; the speaker was not visible in the supplied reference images. No electrical assertion is inferred. |
| **YKV-HW-004** | Exactly one 5 V source is used: USB **or** external 5 V, never both. | H0 | H0-POWER-001 | Power checklist records which source was used. | DOCUMENT | **PASS — limited operator source-choice observation** | Corrected assembly: operator explicitly reported one NodeMCU USB 5 V/2 A input, NodeMCU VIN→HAT pin 2 only, pin 4 unused, and no external 5 V supply, with unpowered continuity cross-check. Meets only this row's source-choice logging criterion, not electrical capability or HW-005. Bounded diagnostics ran on that reported arrangement; current energized state after closing STATUS is not independently measured. |
| **YKV-HW-005** | External supply, if used, is regulated 5 V and at least 3 A. | H0 | H0-POWER-001 | Supply label/model recorded in the test log. | DOCUMENT | **NOT RESOLVED — applicability and label evidence pending** | For the corrected reported route, whether HW-005 applies to the USB-adapter/VIN arrangement is not established; manufacturer/model and regulated label are not recorded. The reported 2 A input rating is not promoted to ≥3 A compliance. USB-only history does not close this new-route question. |
| **YKV-HW-006** | All wiring is completed while unpowered. | H0 | H0-POWER-001 | Checklist confirms power was off during wiring. | DOCUMENT | **PASS — limited operator installation/cross-check observation** | On 2026-11-26 the operator explicitly reported unpowered corrected-route work and a power-off continuity cross-check, no external 5 V, and VIN→pin 2 only. Earlier installation was separately reported unpowered. This meets the installation record only; no historic PCM/WAV becomes corrected-assembly evidence, no electrical/acoustic pass is inferred, and new physical changes remain disallowed without separate approval. |
| **YKV-HW-007** | Electrical DMM measurement (continuity, pin-36 resistance, loaded voltage) is waived for Phase 1 by explicit sponsor decision. No measurement evidence may be claimed. | Phase 1 | H0-POWER-001; waiver review | Document states the waiver; no test record claims a DMM result; risk is listed in §6. | DOCUMENT | **PASS (documentation waiver only)** | The documented waiver/risk acceptance meets this row's documentary criterion, not hardware electrical safety or functionality. No DMM, numeric resistance or loaded-voltage result is claimed. Operator explicitly reported an unpowered continuity-checker control but supplied no instrument identity, method/settings, per-route numeric readings or voltage values. This limited observation is not promoted to waived DMM evidence, electrical safety or a complete continuity certificate. |
| **YKV-HW-008** | AMP_ENABLE active level and the pin-36 mapping must be confirmed by observable behaviour (tone audible only when enabled, silence when disabled) before amplifier control is considered working. | H1 | H1-SINE-001; H1-AMPSEQ-001; H1-AMPERR-002 | Tone test shows audible 1 kHz with enable asserted and silence with enable de-asserted. | ACOUSTIC; SERIAL-HIL for software sequence | **PARTIAL — new-image acoustic+software subchecks PASS; voltage/pin-36 level not measured; H1 open** | Historical runs stay FAIL. Authorized image `D1B03A99...CBCBCD`: enabled `01` has 29 contiguous qualifying 100 ms host 1 kHz windows (2.9 s) on both channels; disabled `02` has zero; both 307/307 writes have **0 active queue events**, amp 1/1 vs 0/0, terminal `esp_error=0`. The one remaining queue event occurs after the explicit-write window with `last_word=00000000`; it is recorded, not relabelled zero. No calibrated SPL, wire voltage or actual active-level measurement exists, so this requirement's full phrase is not closed. See hardware/h1-active-write-queue-diagnosis-20261126.md. |
| **YKV-UI-001** | Status is shown using onboard LED(s) only. | H1 | H0-LED-001; H2A-LED-001; H4-E2E-001 | Each defined state is observable on the board. | DOCUMENT; direct device observation | **PASS (operator visual observation 2026-12-31; pattern vocabulary revised 2027-01-02)** | Implementation increment 2026-12-31 drives the DevKitC-1 onboard addressable RGB LED via RMT on both revision pins (GPIO38 v1.1, GPIO48 first revision). Host pattern test PASS; serial logs recorded ready/blue, wake/green, heartbeat/rainbow and ready/blue transitions. Operator confirmed the LED lit blue in ready state after the initial GPIO38-only image failed to light; the final both-pin image and (earlier) one-pin image series produced the observed blue/green/rainbow sequence, and operator reported “tam istediğim gibi oldu” (exactly as wanted). The 2027-01-02 vocabulary revision removes the Wi-Fi ready blue state, uses solid green only for speech listening and rainbow pulse for active turn processing; see the 2027-01-02 increment below. This is direct operator observation, not a calibrated optical or electrical measurement. |
| **YKV-UI-002** | The software-controllable onboard LED and its active level must be verified on the actual board revision. GPIO number and polarity are **not** fixed by this document. | H0 | H0-LED-001 | `VERIFY`: test log names the LED GPIO and active level, or records that only a non-controllable power LED exists. | DOCUMENT; direct observation | **OPERATOR OBSERVED 2026-12-31** | Onboard WS2812-compatible RGB LED driven with GRB wire order via RMT; firmware drives both GPIO38 (v1.1) and GPIO48 (first revision) and logs `onboard RGB ready gpio=38,48 channels=2`. Historical live serial evidence: `STATUS-LED: mode=ready/blue`, `mode=wake/green`, `mode=heartbeat/rainbow`, `mode=ready/blue`; operator confirmed the LED lit and blue in ready state. Exact board revision is inferred from the working LED and remains an operator statement. The 2027-01-02 firmware keeps the same both-pin driver and logs `STATUS-LED: mode=listening/green`, `processing/rainbow`, `error/red`, `off`. |
| **YKV-UI-003** | No short-press production action exists. The only physical production action is factory reset. | H1 | H1-TRIGGER-001 | Code review shows no short-press handler; only the 30 s hold path exists. | DOCUMENT | NOT EXECUTED | NOT MEASURED — no recorded code review; H1 image exposes only diagnostic serial commands. |
| **YKV-UI-004** | Factory reset requires BOOT (GPIO0) held for 30 s continuously. | H2a | H2A-BOOT30-001 | Hold < 30 s does nothing; hold ≥ 30 s triggers reset. | SERIAL-HIL; NETWORK-HIL | NOT EXECUTED | NOT MEASURED — no threshold run; BOOT30 not implemented in H1 image. |
| **YKV-UI-005** | BOOT must be released before the reboot occurs; the reset action completes only after release. | H2a | H2A-BOOT30-001 | Test log shows release-then-reboot ordering. | SERIAL-HIL; direct observation | NOT EXECUTED | NOT MEASURED. |
| **YKV-UI-006** | Factory reset erases Wi-Fi, STT, TTS, direct-LLM settings and secrets, then boots into AP setup. | H2a | H2A-BOOT30-001; H2A-NVS-REBOOT-001 | After reset, NVS config is absent and AP setup starts. | SERIAL-HIL; NETWORK-HIL | NOT EXECUTED | NOT MEASURED — NVS/portal not implemented in H1 image. |
| **YKV-UI-007** | State indication covers at least: boot, AP setup, STA connecting, idle, capturing, processing, playing, error. Exact blink patterns are an implementation choice; they must be documented. | H1 | H0-LED-001; H2A-LED-001; H4-E2E-001 | Each state is distinguishable and documented in `firmware/README.md`. | DOCUMENT; device observation | **IMPLEMENTED; partial live observation 2026-12-31 (pattern vocabulary revised 2027-01-02)** | Pattern vocabulary documented in `firmware/README.md`: error solid red latched; active turn processing rainbow pulse (starts at capture end, continues through STT/LLM/thinking/TTS playback independent of `ykv_thinking_active()`, ends at the follow-up listening window, silent close, Stop, error or AirPlay preemption); listening solid green (wake/initial capture after the cue and the post-playback follow-up window, until speech, Stop or the 6000 ms silent close); idle off (Wi-Fi readiness is not indicated). Host `status_led_pattern` test PASS (5/5, 2027-01-02). Historical 2026-12-31 live observation recorded blue ready -> green wake -> rainbow heartbeat -> blue ready; error red was observed live. The 2027-01-02 build was OTA-installed to `ota_1` and confirmed valid; direct visual/photo observation of the revised green/rainbow/off vocabulary is not yet recorded. |
| **YKV-PRV-001** | AP mode opens only when: (a) no valid Wi-Fi configuration exists on first setup, or (b) the last configuration attempt was unsuccessful, or (c) factory reset just occurred. | H2a | H2A-AP-001; H2A-SAVE-NEG; H2A-BOOT30-001; H2A-NO-FALLBACK-001 | Each trigger produces AP mode; a normal boot with valid config never does. | NETWORK-HIL; SERIAL-HIL | NOT EXECUTED | NOT MEASURED — see section 2.2 for the failed-configuration boundary. |
| **YKV-PRV-002** | Setup AP is open (no Wi-Fi password). | H2a | H2A-AP-001 | AP is joinable without a key. | NETWORK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-PRV-003** | Captive portal is automatic: common captive-portal probe requests are redirected to the portal, and DNS capture routes HTTP requests to the device. | H2a | H2A-CAP-ANDROID; H2A-CAP-IOS; H2A-CAP-WINDOWS | Android, iOS and Windows each show the captive-portal prompt and open the portal, or the documented fallback URL works. | NETWORK-HIL | NOT EXECUTED | NOT MEASURED — no platform/version records. |
| **YKV-PRV-004** | Portal lists visible networks, accepts SSID and password, and reports join failure with a distinguishable message. | H2a | H2A-SAVE-001; H2A-SAVE-NEG | Wrong password produces a failure message; correct password joins. | NETWORK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-PRV-005** | On successful join the AP closes and the device continues in STA mode. | H2a | H2A-SAVE-001 | AP disappears after join; STA link is up. | NETWORK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-PRV-006** | Wi-Fi credentials persist in NVS and survive reboot. | H2a | H2A-NVS-REBOOT-001 | Reboot reconnects without portal interaction. | SERIAL-HIL; NETWORK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-PRV-007** | If the join attempt fails, the device stays in AP mode so setup can be retried. | H2a | H2A-AP-RETRY-001; H2A-SAVE-NEG | Failed join returns to portal, not to a dead STA loop. | NETWORK-HIL | NOT EXECUTED | NOT MEASURED — this is the initial-provisioning case in section 2.2. |
| **YKV-PRV-008** | Portal assets are served from the device, with no CDN, external font, or external script. | H2a | H2A-PORTAL-ASSET-001 | Page loads with WAN blocked; asset size is recorded. | NETWORK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-PRV-009** | Portal supports changing Wi-Fi, STT, TTS and direct-LLM settings after setup, and a diagnostics view showing firmware version, IP, RSSI and last error. | H2a | H2A-PORTAL-001; H2A-PORTAL-SEC-001 | Each field can be read and written after setup. | NETWORK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-NET-001** | After setup, the same portal is reachable over HTTP via mDNS. | H2a | H2A-MDNS-001 | Portal opens from a phone and a desktop on the same LAN. | NETWORK-HIL | NOT EXECUTED | NOT MEASURED — no mDNS implementation/run. |
| **YKV-NET-002** | mDNS hostname is stable and documented; on collision the device uses a deterministic suffix. | H2a | H2A-MDNS-AP-001; H2A-MDNS-001 | Two devices on one LAN are both reachable. | NETWORK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-NET-003** | When Wi-Fi is missing, the device retries STA with exponential backoff. AP is **not** reopened. | H2a | H2A-ROAM-LOSS-001; H2A-NO-FALLBACK-001 | 10-minute disconnect test shows repeated retries and no AP. | NETWORK-HIL | NOT EXECUTED | NOT MEASURED — post-setup no-AP rule in section 2.2. |
| **YKV-NET-004** | mDNS failure has a documented fallback (device IP shown in diagnostics/serial, and status indication). | H2a | H2A-MDNS-001; H2A-LED-001 | Test with mDNS blocked still yields a reachable portal. | NETWORK-HIL; SERIAL-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-NET-005** | A conversation turn never starts while the STA link is down. | H4 | H2A-NO-FALLBACK-001; H4-E2E-NEG-003 | Disconnect during idle leaves device idle; no provider request is attempted. | NETWORK-HIL; REAL-UPSTREAM | **ACCEPTED product behavior; original NOT EXECUTED** | Final physical acceptance supersedes the obsolete “no turn engine” snapshot. Modern implementation gates wake/turn requests on STA and synchronized time. |
| **YKV-CFG-001** | All runtime configuration is decoded from a valid schema-4 `appcfg` active blob at boot. No provider, model, voice, agent, host or key literal exists in source, binary defaults or portal markup. | Gate not stated (rules) | H0-CONTRACT-001; H0-SECRET-SCAN-001; HOST-UNIT-PORTAL-CONFIG-001 | Repository and binary string audit finds approved placeholders only, with no compiled secret/default identity. | DOCUMENT; HOST-UNIT | NOT EXECUTED | NOT MEASURED — schema-4 implementation and host config tests exist (10/10 host ctest PASS), but no repository/binary/portal secret audit or physical H2A closure is recorded; H1 image has no product config. |
| **YKV-CFG-002** | Missing or invalid required field ⇒ device does not start a conversation loop; it reports the field. | Gate not stated (rules) | H2A-CFG-FIELD-001; H2A-SAVE-NEG; HOST-UNIT-PORTAL-CONFIG-001 | Boot with a required secret absent from an otherwise valid blob shows the field name and stays safe; invalid base URL or missing model/authorization fails closed. | HOST-UNIT; SERIAL-HIL; NETWORK-HIL | NOT EXECUTED | HOST-UNIT parser coverage exists (10/10 host ctest PASS); full serial/network H2A closure is NOT MEASURED and no live secret test is claimed. |
| **YKV-CFG-003** | Schema-4 configuration uses complete submitted/active blobs with u32 generations and a final commit marker; partial writes never activate a half-valid configuration. | Gate not stated (rules) | H2A-POWERLOSS-001; HOST-UNIT-PORTAL-CONFIG-001 | Fault-injected submit/commit/boot cases preserve the last valid generation or fail closed, never select partial JSON/old secrets. | HOST-UNIT; SERIAL-HIL | NOT EXECUTED | HOST-UNIT config-store mock coverage exists; physical `appcfg` keys are `submitted`, `active`, `meta`. Power-loss generation wraps/commit/recovery remain NOT MEASURED on device. |
| **YKV-CFG-004** | `headers_json` is strict input-only per-service JSON; actual values are retained only as `.authorization_value`. GET has configuration booleans only, and no secret or masked/generated secret representation is returned. Missing/empty secret retains; password null separately clears Wi-Fi. | Gate not stated (rules) | H2A-PORTAL-SEC-001; HOST-UNIT-PORTAL-CONFIG-001 | Exact one-member Authorization grammar, duplicate/other headers, visible-ASCII/nonspace/no-CRLF bounds, no-echo/readback and all retain/password-null cases pass. | HOST-UNIT; NETWORK-HIL | **PARTIAL / implementation differs from canonical grammar** | HOST-UNIT parser coverage exists (10/10 host ctest PASS); live portal NETWORK-HIL closure is NOT MEASURED. Implemented schema-4 `appcfg` public/POST contract uses per-service `authorization_header` full-line fields and `headers_configured` booleans rather than the canonical input-only `headers_json` object; no secret is masked/generated or read back. This canonical/implementation difference is a recorded review finding, not a pass. |
| **YKV-CFG-005** | Schema changes use schema 4 `appcfg`. Older, downgraded or unknown configurations fail closed with no migration or old-secret reuse. An explicit authorized first-setup provisioning save replaces an incompatible-schema `appcfg` namespace with a fresh schema-4 generation 1. | Gate not stated (rules) | H2A-CFG-VERSION-001; HOST-UNIT-PORTAL-CONFIG-001 | Unknown/old submitted and active data are rejected without silently migrating or entering a turn; no legacy `oc.*` secret is imported; an authorized provisioning save replaces an old-schema namespace with generation 1 while corrupt schema-4 records still fail closed. | HOST-UNIT; SERIAL-HIL; NETWORK-HIL (partial) | **PARTIAL** | HOST-UNIT `config_store_esp_mock` covers old-schema rejection, first-setup replacement to generation 1, failed-first-setup retry and corrupt-schema-4 non-overwrite (10/10 host ctest PASS, unsanitized MinGW). SERIAL-HIL: post-fix COM7 boot with schema-3 NVS records logged `No committed schema-4 configuration; opening setup AP` and `Incompatible appcfg schema; provisioning will replace it`, then `Setup AP ready` at generation 0 (firmware `0xfb6e0`); after the authorized provisioning save to `corpse`, a fresh boot logged `Verified Wi-Fi configuration generation 1; STA-only boot` and `STA ready: 192.168.2.117`. NETWORK-HIL partial: current firmware `332c19f-dirty`/`0xfb720` `GET /api/diagnostics` reported `generation:1`, `sta_connected:true`, `ap_active:false`, `join_state:"connected"`, `portal_asset_bytes:12962` (prior `de04107-dirty` image reported 13013); `GET /api/config` reported `schema:4`, `wifi_ready:true`, `complete:false` with no secrets. H2a acceptance (captive prompts, full-service save, BOOT30, mDNS collision) and physical power-loss generation wrap remain NOT MEASURED. |
| **YKV-SEC-001** | Upstream TLS certificate validation is mandatory for STT, TTS and LLM. Disabling validation is not a supported option. | H2b | H2B-TLS-001 | A wrong/expired certificate fails the request; no bypass switch exists. | DEV-MOCK-HIL for negatives; REAL-UPSTREAM for closure | NOT EXECUTED | NOT MEASURED — no TLS client exists. |
| **YKV-SEC-002** | SNTP time sync is required before TLS requests; failure is reported and blocks the turn. | H2b | H2B-SNTP-001; H2B-TLS-001 | Boot with SNTP blocked produces a clear error, not an unvalidated request. | DEV-MOCK-HIL; NETWORK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-SEC-003** | Logs never contain secrets or conversation content. Diagnostics may contain status codes, timings, sizes and error IDs. | H2b | H2B-LOG-SECRET-001 | Log audit with a live turn shows no key, transcript or response text. | SERIAL-HIL; REAL-UPSTREAM log review | NOT EXECUTED | NOT MEASURED. |
| **YKV-SEC-004** | Phase 1 explicitly accepts the risk of unencrypted NVS/flash and of an unauthenticated, open HTTP portal. Portal authentication/CSRF protection is **out of scope** for Phase 1 by sponsor decision. | Phase 1 | H0-CONTRACT-001; risk record | Document records the acceptance; no claim of portal authentication is made. | DOCUMENT | **ACCEPTED RISK** | Risk is recorded in requirements section 6; it is not a security test pass. |
| **YKV-SEC-005** | Physical access is treated as a full-compromise boundary in Phase 1. | Phase 1 | README security review | Risk statement present in README security section. | DOCUMENT | **PASS (documentation only)** | Root README security section records full compromise on physical access to unencrypted NVS/flash, plus the accepted open-portal/LAN scope boundary. No mitigation or runtime security test is claimed. |
| **YKV-SEC-006** | No credential is committed to the repository or written to a build artifact other than the device's own NVS. | Phase 1 | H0-SECRET-SCAN-001 | Secret scan of repo and build output is clean. | DOCUMENT | NOT EXECUTED | NOT MEASURED — no recorded secret scan; this matrix makes no credential-containing claim. |
| **YKV-AUD-001** | Microphone capture is I2S at 48 kHz, stereo, 32-bit slot (S32_LE), matching HAT V1. | H0 | H1-MICRAW-001; H1-MICIND-002 | Raw capture is produced and its format documented. | DOCUMENT plus SERIAL-HIL; gate-level ACOUSTIC | **PARTIAL** | Image `AEB08F61...4A7` supplied sixteen corrected-assembly records, each with ten ordered CRC-valid blocks/RAW S32 stereo at the nominal 48 kHz; zero host overflow and terminal `esp_error=0`. Tone stimulus gives reproducible raw 1 kHz association. GPIO/HAT V1 physical inspection is still PARTIAL, physical microphone origin/independent inbox response and intelligibility remain unverified; transport is not a complete gate PASS. |
| **YKV-AUD-002** | Meaningful bit position inside the 32-bit slot is verified by inspecting captured samples; a shift is applied only if evidence requires it. | H1 | H1-MICRAW-001; H1-MICIND-002 | `VERIFY`: test log states the observed alignment and the chosen shift. | SERIAL-HIL plus ACOUSTIC | **FAIL / NOT VERIFIED** | Corrected-assembly tone controls show a reproducible stimulus-associated 1 kHz component. Independently, all 57,600 six-run raw slot words have low nine bits only `0x000`/`0x1ff`. That storage pattern and standard I2S do not select 8 versus 9 meaningful shift or sensor resolution; initial proposed `>>8` is withdrawn. Physical origin/map/intelligible known token are still absent, so no alignment shift is selected or applied. |
| **YKV-AUD-003** | Device converts to 16 kHz mono s16le for STT using decimation plus an adequate low-pass filter, not decimation alone. | H1b | H1B-CONVERT-001 | Spectrum/alias check recorded; speech intelligible in resulting WAV. | SERIAL-HIL; ACOUSTIC; HOST-UNIT | **PARTIAL software evidence** | **INTEGRATED:** production `audio_product.c` calls the shared 36-tap Q15 FIR + 3:1 single-slot converter once per 10 ms block with one initialized converter per session. Final `-Werror` firmware built from identical executable source (`yankivo.bin` 977104 B): controlled run image `12D2FA99CD8D6261FDCCC53465F645B029F81F28BFC00BBBBAC3183FC8E179E2`, soak image `CED43E68D898A7660E433B21BE928F515160A900C852D59612B3A34E156B4B00`, and final comment-only rebuild/flashed image `3C312081489C4FC90E165D34F1B4B7B3A89C4F9B3F21ADF2AEE389226C61A758` (embedded metadata differs). Host Unity 8/8 pass including DC/startup, zero, slot discrimination (no L+R), 480/481 continuity, clipping, invalid arguments and KISS alias checks. Device measurements are software evidence only (`docs/capture-dsp-measurements.md`): controlled 20-word CPU min 342/p50 348/p90 364/p95 408/p99 515/mean 356.46 us over 7632 blocks, max 936 us/94 >500 us; final-image soak (615.1 s wall, 87 cycles/161 sessions/53374 blocks) min 342/p50 347/p90 392/p95 441/p99 532/mean 359.78 us, max 1355 us/1036 >500 us, so the hard <500 us maximum is NOT met; stack watermark 5656-9536 B; ovf=0 every session (78.3 s controlled + 533.7 s captured in repeated-session soak, not one continuous 10-minute capture); DRAM static delta +64 B but IRAM `.iram0.text` +4896 B (total internal SRAM +4960 B if code counted), binary delta +896 B. Old/new same-20-word controlled proxy: mean RMS 109.61 -> 98.30 (-0.946 dB), CER 0.2589 both (29/112 edits), direct STT 0/20 missing both, local no_speech 5 -> 8/20. No calibrated acoustic/H1b acceptance is claimed. A 2026-12-26 three-repeat 10-turn physical follow-up check completed 30/30 answers and 30/30 6000 ms silent local closes with CAP-SES ovf=0, but 2/3 runs had STT PCM-ring drops (88, 168/28 blocks) while one run was fully lossless; see the same measurement document. |
| **YKV-AUD-004** | A 1 kHz tone test proves the amplifier path independently of the microphone path. | H1 | H1-SINE-001; H1-AMPSEQ-001; H1-AMPERR-002 | Tone audible; no tone when AMP_ENABLE is inactive. | ACOUSTIC; SERIAL-HIL | **PASS for bounded acoustic software-assisted subcheck; H1 overall remains open** | New authorized image: one enabled host 2-channel WAV has 29 contiguous 0.1 s qualifying 1 kHz windows (2.9 s); disabled WAV has zero qualifying windows, with clean 307/307 write counters and **0 active queue events** in both. Operator's earlier independently reported hearing reviewed only prior pair and is not reattributed to this run. Uncalibrated; no SPL, absolute silence, GPIO voltage or physical active-level was measured. The extra derived `==3.0 s` helper condition is rejected, not the pre-existing 10-window criterion. Historical failures stay preserved. |
| **YKV-AUD-005** | Capture uses a bounded ring with an explicit byte budget. Target utterance length is 12 s (16 kHz × 2 B × 12 = 384 000 B); this is a target, not a claim that it fits internal RAM. Actual placement must be measured. | H2c | H2C-MEM-001 | Memory report states achieved capacity and buffer placement. | SERIAL-HIL | NOT EXECUTED | NOT MEASURED — the 100 ms H1 buffer is not the product ring or a memory-budget result. |
| **YKV-AUD-006** | The ring never overflows silently: overflow truncates by documented policy and flags the turn. | H1b | H1B-OVERRUN-001 | Overrun test shows truncation and a flagged result. | SERIAL-HIL | NOT EXECUTED — host-unit development only | NOT MEASURED on device. **HOST-UNIT only:** bounded ring implements whole-write rejection with retained queued bytes, `overrun`/`truncated_writes`/`discarded_bytes` accounting (saturating, not wrapping), exact-capacity acceptance, wrapping byte-for-byte reads, null/inconsistent-state rejection without phantom loss, and guarded memory. Serialized call contract, not lock-free. No turn-level overrun, no flagged real turn and no H1b acceptance. |
| **YKV-AUD-007** | Voice activity detection is device-side and energy-based, with parameters as initial values: arming 1500 ms, speech start 250–300 ms, silence close 800 ms, no-speech cancel 5 s, max command 12 s, post-roll 150–200 ms, cooldown 500 ms. | H1b | H1B-VAD-001 | Each parameter is configurable or documented as fixed; a timing test log exists. | SERIAL-HIL | NOT EXECUTED — host-unit development only | NOT MEASURED on device. **HOST-UNIT only:** fixed parameters are documented and exercised at 20 ms per frame (1500 arming; 240 ms pre-roll/260 ms start; 800 close; 5000 no-speech with no post-roll; 600 frames = 12000 ms maximum; 8×20 ms post-roll before one-shot `turn_ready`; 500 ms cooldown then re-arming; second-turn latch reset). No physical-speech timing, no device execution and no H1b acceptance. |
| **YKV-AUD-008** | Microphone capture is stopped for the entire playback of a response; the device must not trigger on its own output. | H4 | H4-E2E-PLAYBACK-001 | No self-trigger during 20 consecutive playbacks. | ACOUSTIC; SERIAL-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-STT-001** | STT is called directly at `{stt.base_url}/audio/transcriptions` over HTTPS. | H3 | H3-STT-REAL-001; H4-CONTRACT-CHAIN | Request observed at the configured host; no intermediate Yankivo service. | REAL-UPSTREAM | **BLOCKED** | No STT address, identity or credential is available; no request made. H1 is also not closed. |
| **YKV-STT-002** | Request is `multipart/form-data` with an explicit filename, content type and `Content-Length`. Body is assembled from the bounded ring; no chunked upload is required. | H3 | DEV-STT-MOCK-001; H3-STT-REAL-001 | Server receives a complete, correctly sized body. | DEV-MOCK-HIL; REAL-UPSTREAM | **BLOCKED** | Real acceptance blocked by missing configuration; mock shape test not executed. |
| **YKV-STT-003** | Streaming upload from the ring is preferred where it can be done without chunked transfer; if not possible, a single bounded body is used. The server is not assumed to support streaming. | H3 | DEV-STT-MOCK-001; implementation-note review | Implementation notes state which mode is used and why. | DOCUMENT; DEV-MOCK-HIL | NOT EXECUTED | No recorded client/implementation-note review. Real-upstream testing is separately BLOCKED by missing configuration. |
| **YKV-STT-004** | Fields sent: `model` from NVS, `language` (default `tr`), `response_format=json`, `temperature=0`. Audio is 16 kHz mono s16le wrapped in a WAV container. | H3 | DEV-STT-MOCK-001 | Mock endpoint validates every field and the WAV header. | DEV-MOCK-HIL | NOT EXECUTED | No mock request executed; real-upstream identity/configuration unavailable. |
| **YKV-STT-005** | Response text is read from the JSON `text` field and normalized to one safe UTF-8 line: invalid UTF-8 bytes, controls and invisible format characters are dropped, whitespace is collapsed and ends are trimmed; printable content is preserved. | H3 | DEV-STT-MOCK-001 | Parsing test covers empty, control-only, invalid-byte, printable-Unicode and buffer-bound results. | DEV-MOCK-HIL | NOT EXECUTED | NOT MEASURED — host parser coverage exists; device mock not executed. |
| **YKV-STT-006** | Result shorter than 2 characters or punctuation-only ⇒ no LLM call, no TTS call, turn ends quietly with a status indication. | H3 | DEV-STT-MOCK-001; H4-E2E-NEG-003 | Test shows zero downstream requests. | DEV-MOCK-HIL; REAL-UPSTREAM | NOT EXECUTED | No recorded mock/turn observation; H3/H4 prerequisites are not met. |
| **YKV-STT-007** | `language` rejection by the server is a configuration/compatibility error; the device must not silently drop the field. | H3 | DEV-STT-MOCK-001 | Mock returning 400 for `language` produces an explicit error. | DEV-MOCK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-STT-008** | Body size is checked against `stt.max_upload_bytes` before sending; oversized input is rejected locally. | H3 | DEV-STT-MOCK-001 | Oversize test produces no network request. | DEV-MOCK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-TTS-001** | TTS is called directly at `{tts.base_url}/audio/speech` over HTTPS. | H4 | H4-TTS-REAL-001; H4-CONTRACT-CHAIN | Request observed at the configured host; no intermediate service. | REAL-UPSTREAM | **BLOCKED** | No TTS address, identity or credential available; no request made. |
| **YKV-TTS-002** | Request fields: `model`, `voice`, `input`, `response_format=wav`, `speed`. Model and voice come from NVS. | H4 | DEV-TTS-MOCK-001 | Mock endpoint validates the JSON body. | DEV-MOCK-HIL | NOT EXECUTED | NOT MEASURED — no TTS client. |
| **YKV-TTS-003** | Input text has no fixed character cap; it is not rewritten for a speech provider, but split at sentence/word boundaries into ~180-scalar pieces with no piece-count cap and limited only by the request/heap budget. Provider-specific text guidance belongs in the LLM system prompt. | H4 | DEV-TTS-MOCK-001; H4-E2E-NEG-003 | Long-text test shows complete concatenated playback with no truncation. | DEV-MOCK-HIL | NOT EXECUTED | HOST-UNIT uncapped TTS chunking/no-piece-cap and raw-input coverage exists; device/acoustic long-text closure is NOT MEASURED. |
| **YKV-TTS-004** | Only WAV output is accepted. Compressed formats are not supported in Phase 1. | H4 | DEV-TTS-MOCK-001 | Non-WAV response is rejected with a clear error. | DEV-MOCK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-TTS-005** | WAV `fmt ` and `data` chunks are validated before playback; malformed or truncated audio is rejected. | H4 | DEV-TTS-MOCK-001 | Corrupt-header and truncated-body tests fail cleanly. | DEV-MOCK-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-TTS-006** | Playback is streamed: audio is consumed and played in bounded chunks, not buffered as a whole response. | H4 | H2C-MEM-001; H4-TTS-SPEAKER-002 | Peak heap during playback stays within the H2c budget. | SERIAL-HIL; ACOUSTIC | NOT EXECUTED | NOT MEASURED. |
| **YKV-TTS-007** | Sample rates 16, 24 and 48 kHz are resampled with a bounded converter to 48 kHz stereo 32-bit for I2S. | H4 | DEV-TTS-MOCK-001; H4-TTS-SPEAKER-002 | Each rate produces correct pitch and duration on hardware. | DEV-MOCK-HIL; ACOUSTIC | NOT EXECUTED | NOT MEASURED. |
| **YKV-TTS-008** | Amplifier sequence: start I2S TX → wait 5–10 ms → AMP_ENABLE high → send PCM → AMP_ENABLE low → stop TX. AMP_ENABLE is low on every error path. | H4 | H1-AMPSEQ-001; H1-AMPERR-002; H4-E2E-NEG-003 | Sequence captured in logs; error-path test leaves amplifier off. | SERIAL-HIL; ACOUSTIC | NOT EXECUTED | NOT MEASURED — authorized H1 image's bounded software/acoustic pair is not H4 product playback acceptance; H1 remains open. |
| **YKV-TTS-009** | At most three external TLS sessions exist, used sequentially, never concurrently. | H2c/H4 | H2C-MEM-001; H2B-TLS-001; H4-CONTRACT-CHAIN; H5-TLS-MEM-003 | Memory and connection report shows no overlap. | SERIAL-HIL; REAL-UPSTREAM | NOT EXECUTED | NOT MEASURED — no TLS client/session trace. H2c owns memory proof; H4 additionally traces non-overlapping external TLS in the device-direct chain. |
| **YKV-LLM001** | The device calls only `{llm.base_url}/chat/completions` directly over validated HTTPS. It sends the exact retained `llm.authorization_value` as the sole `Authorization` header value, with no other custom authentication/session/gateway header and no credential in URL/body. | H4 | H4-LLM-REAL-001; H4-CONTRACT-CHAIN; DEV-LLM-MOCK-001 | Sanitized header-name/body audit proves exact path, retained-value use without transformation, no additional auth identity and no intermediate service. | REAL-UPSTREAM | **BLOCKED** | No direct LLM address, model identity or credential available; no request made. No matching main runtime client exists. |
| **YKV-LLM002** | Request and response are bounded non-streaming JSON using the frozen envelope below, with request buffers sized dynamically from the heap budget (no fixed transcript character cap) and a mechanical 16,384 B complete response-body input cap. Response Content-Type must be JSON and `choices[0].message.content` a nonempty string with no fixed character cap. Wrong Content-Type, empty or multi-element `choices`, wrong shapes/types, malformed JSON, streaming, truncation, oversized content or responses exceeding the cap are rejected; no partial answer reaches TTS. | H4 | HOST-UNIT-LLM-PARSER-001; DEV-LLM-MOCK-001 | Host parser and device mock cases distinguish parse acceptance from truncation/cap rejection for each listed invalid shape. | HOST-UNIT; DEV-MOCK-HIL | **PARTIAL** | HOST-UNIT parser coverage exists (10/10 host ctest PASS, including uncapped answer extraction/validation and exact request sizing); real device/provider DEV-MOCK-HIL and upstream closure remain NOT EXECUTED. Dynamic sizing is not a measured heap claim. |
| **YKV-LLM003** | Outbound `model` is exactly `llm.model_id`; there is no compiled/default model, agent, chat identity, conversation ID, automatic model discovery or `/models` call. | H4 | DEV-LLM-MOCK-001; HOST-UNIT-LLM-PARSER-001; H0-CONTRACT-001 | Request/config audit shows only configured `model`; no management request or fallback identity. | DOCUMENT; HOST-UNIT; DEV-MOCK-HIL | **NOT EXECUTED** | No direct LLM model configuration, product implementation or audit. Absence of `/models` is a planned assertion, not a measured pass. |
| **YKV-LLM004** | No tools, tool choices, function calls or execution are requested or performed. Tool-related messages and replies (`tool_calls`, tool/function messages, finish reasons requiring a tool, or non-text tool JSON) are rejected, never treated as an answer. | H4 | HOST-UNIT-LLM-PARSER-001; DEV-LLM-MOCK-001 | Tool-shaped request/response fixtures are rejected without tool execution or TTS text forwarding. | HOST-UNIT; DEV-MOCK-HIL | **NOT EXECUTED** | Planned only; no tool-request or execution path is claimed as integrated or tested. |
| **YKV-LLM005** | Cancellation closes the existing HTTP socket, releases request resources and starts no second HTTP cancellation or replacement request. | H4 | H4-E2E-NEG-003; DEV-LLM-MOCK-001 | Cancel test shows one request/socket close and no subsequent request for that turn; next turn can use a fresh socket. | DEV-MOCK-HIL; SERIAL-HIL | **BLOCKED** | No turn/socket implementation or configured upstream. |
| **YKV-LLM006** | Each request carries text only: the saved optional `system_prompt` as the leading `role=system` message (omitted when empty) followed by current transcript in exactly one `role=user` message in `messages`, plus configured `model` and `stream=false`. There is no assistant/tool/history message and no other service's configuration, identity, host, credential or audio in the body. | H4 | DEV-LLM-MOCK-001; HOST-UNIT-LLM-PARSER-001 | Body audit finds the frozen fields, optional system message, one current user message and no foreign configuration or secret. | HOST-UNIT; DEV-MOCK-HIL | **PARTIAL** | HOST-UNIT request-body tests cover exact system+user order, escaping and empty/NULL omission; device/provider closure remains NOT EXECUTED. |
| **YKV-LLM007** | Upstream connect/read/overall timeout, HTTP status error, TLS failure, disconnect or response validation failure ends the turn safely with an error indication and idle/recoverable state; the next valid turn works. | H4 | DEV-LLM-MOCK-001; H5-RECOVERY-002 | Controlled fault matrix shows bounded failure, no hang/reboot/amplifier enable/partial TTS and next-turn recovery. | DEV-MOCK-HIL; REAL-UPSTREAM | **BLOCKED** | No direct LLM client/turn engine or upstream credentials. |
| **YKV-LLM008** | No transcript, answer or request history is persisted on the device or sent in later turns. Each request is stateless and contains current transcript only; no remote conversation context or service-side memory is assumed or claimed. | H4 | H4-LLM-STATELESS-001; DEV-LLM-MOCK-001 | Consecutive-turn sanitized request comparison and NVS/RAM review show no transcript/answer history or conversation identifier and no history-dependent second body. | SERIAL-HIL; DOCUMENT | **NOT EXECUTED** | This renamed planned test has no execution record and is not legacy acceptance. No product state or history path is claimed. |
| **YKV-LLM009** | STT, LLM and TTS hostname, port/path and complete Authorization value are independently configured under their own logical fields. No shared auth object, cross-service secret forwarding, custom alternate header or secret alias is allowed; each service obeys the §4.5 strict per-service `headers_json` input grammar. | H4/CFG rules | HOST-UNIT-PORTAL-CONFIG-001; H2A-PORTAL-SEC-001; DEV-LLM-MOCK-001 | Different hosts/credentials per service yield isolated outbound requests; malformed/duplicate/alternate headers are rejected without update, disclosure or use by another service. | HOST-UNIT; NETWORK-HIL; DEV-MOCK-HIL | **NOT EXECUTED** | Planned config-integrity coverage. Host schema-4 parser and test-record duplicate/Authorization checks exist (10/10 host ctest PASS), but no live portal schema-4 runtime or provider credential isolation test is recorded. Review finding: canonical `headers_json` is not implemented; test records retain historical header arrays/extras, and the portal UI restricts Authorization to each panel's dedicated field. |
| **YKV-WAKE-001** | H4 requires a ready pre-trained **English** microWakeWord model embedded in firmware. No custom Turkish model, no training, no fine-tuning. | H3b | H3B-WAKE-001 | Firmware contains the model; build log names its source and license. | ACOUSTIC; SERIAL-HIL | NOT EXECUTED | NOT MEASURED — no wake model or H3b build. |
| **YKV-WAKE-002** | Model source and license are included in the repository third-party notices. | H3b | H3B-NOTICE-001 | Notice file lists model name, source URL and license. | DOCUMENT | **PASS — provenance/notice recorded** | See [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md); ESP-SR 2.6.2 upstream license notice retained. Original NOT EXECUTED is superseded only in this documentary respect. |
| **YKV-WAKE-003** | The exact model file and its wake phrase are **not** fixed by this document; they are a verification item. | H3b | H3B-WAKE-001; H3B-NOTICE-001 | `VERIFY`: chosen model, phrase and license recorded before H3b closes. | DOCUMENT | NOT EXECUTED | NOT MEASURED. |
| **YKV-WAKE-004** | Wake detection uses 16 kHz, 10 ms frames consistent with the microphone pipeline. | H3b | H3B-WAKE-001 | Frame timing matches capture. | SERIAL-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-WAKE-005** | False-accept and false-reject rates are measured in quiet and noisy conditions and recorded; they are targets, not pre-approved numbers. | H3b | H3B-WAKE-001 | Measurement table exists; any threshold is sponsor-approved later. | ACOUSTIC | NOT EXECUTED | NOT MEASURED — no FAR/FRR. |
| **YKV-WAKE-006** | Wake is disabled during playback and during processing. | H3b | H3B-WAKE-001; H4-E2E-PLAYBACK-001 | No wake event during playback tests. | ACOUSTIC; SERIAL-HIL | NOT EXECUTED | NOT MEASURED. |
| **YKV-WAKE-007** | A controlled test trigger exists for H1–H3 so a turn can be started before wake is integrated. It is not a shipped user feature. | H1 | H1-TRIGGER-001 | Trigger documented and removable by build flag. | DOCUMENT | NOT EXECUTED | NOT MEASURED — H1 image exposes diagnostic serial commands, not a reviewed/removable product trigger. |
| **YKV-SYS-001** | Device states: `boot, ap_setup, sta_connecting, idle, arming, capturing, uploading, waiting, playing, error`. | H4 | H4-E2E-001 | Every state is reachable and logged. | SERIAL-HIL | NOT EXECUTED | NOT MEASURED — H1 image has no product state machine. |
| **YKV-SYS-002** | A turn is: wake/trigger → capture with VAD → STT → LLM → TTS → playback → idle. | H4 | H4-E2E-001 | 10/10 quiet-room turns complete. | ACOUSTIC; REAL-UPSTREAM | **BLOCKED** | No wake, turn engine, upstream configuration or H1 closure. |
| **YKV-SYS-003** | Any failure returns the device to `idle` (or `error` with recovery) without reboot and without leaving the amplifier enabled. | H4 | H4-E2E-NEG-003 | Fault injection for each error ID passes. | SERIAL-HIL; DEV-MOCK-HIL | **BLOCKED** | No error-path implementation; H1 amplifier control not accepted. |
| **YKV-SYS-004** | Watchdog covers network waits and playback; a hung turn is aborted. | H4 | H4-E2E-WATCHDOG-001; H5-RECOVERY-002 | Induced hang is aborted. | SERIAL-HIL | NOT EXECUTED | NOT MEASURED — the earlier H1 watchdog is a failure observation, not H4 watchdog acceptance. |
| **YKV-SYS-005** | No secrets, transcripts or response text are logged at any level. | H4 | H2B-LOG-SECRET-001; H4-E2E-001 | Log audit passes. | SERIAL-HIL; REAL-UPSTREAM | NOT EXECUTED | NOT MEASURED. |
| **YKV-SYS-006** | A full turn must not require the portal to be open. | H4 | H4-E2E-001 | Portal closed during 10-turn test. | ACOUSTIC; REAL-UPSTREAM | **BLOCKED** | No turn engine or portal. |

## 4. Gate coverage index

All gate statuses below were current dispositions **at their recorded historical snapshot**, not
projections or current product work. A later gate could not retroactively convert a failed original
capture into a pass. The separate final end-user acceptance supersedes the blanket blocked/no-runtime
readiness summary without rewriting the old evidence.

| Gate | Requirement coverage | Authoritative exit criteria | Status | Measurement |
| --- | --- | --- | --- | --- |
| **H0** | YKV-HW-001–006; YKV-UI-002; YKV-AUD-001 (H0 phase); YKV-CFG-001 planning only | Dated board/HAT identity, a completed unpowered wiring/power/BTL checklist, pin constants, LED controllability recorded/absent | PARTIAL operator observations — gate open | Wrong-pinout-based historical observations stay withdrawn. On 2026-11-26 operator reported unpowered correction/continuity cross-check, actual-label routing, BTL/service cable, single NodeMCU USB input/no external 5 V, and VIN→pin 2 only. HW-004/006 now meet only limited documentary criteria; HW-005 applicability/adapter-label evidence remains unresolved. `HW-001/002` remain PARTIAL because exact identity and full visual mapping proof are absent. Exact LED verification and H0-phase microphone physical response remain open; serial/hash/logs cannot close them. |
| **H1** | YKV-HW-008; YKV-UI-001; YKV-UI-003; YKV-UI-007; YKV-AUD-002; YKV-AUD-004; YKV-WAKE-007. H0-phase `AUD-001` raw-capture criterion remains separately pending | Intelligible microphone WAV, audible 1 kHz with enable and silence without, 32-bit slot alignment recorded | **FAIL — gate open; authorized image passes bounded tone software/acoustic subchecks** | Historical image `AEB08F61...4A7` retains four active-write FAILs and its 3.0 s enabled/zero disabled host comparison. Authorized `D1B03A99...CBCBCD` adds one pair with zero active events, successful cleanup and measured 2.9 s enabled / zero disabled host windows. This is not an exact-3-s claim or physical underrun/level test. Six-run host-tone microphone series has strong last-30 ms stimulus-associated raw response, but first-60 ms common content prevents separating physical pickup from coupling. Known-token intelligibility, two-microphone mapping, alignment, H0/LED/trigger remain open. |
| **H1b** | YKV-AUD-003; YKV-AUD-006; YKV-AUD-007 | 16 kHz conversion with alias check, VAD timing, overrun test | BLOCKED | NOT MEASURED — H1 not closed and no converted stream/VAD/overrun run. |
| **H2a** | YKV-UI-004–006; YKV-PRV-001–009; YKV-NET-001–004; YKV-CFG-002–005 | AP triggers/captive/network/persistence/close; mDNS portal; BOOT30; 10-minute backoff with no AP | NOT EXECUTED | NOT MEASURED — no portal/NVS/Wi-Fi implementation in H1 image. |
| **H2b** | YKV-SEC-001–003 | Wrong/expired certificate fails; SNTP failure blocks; live log audit clean | NOT EXECUTED | NOT MEASURED — no TLS/SNTP client or live turn. |
| **H2c** | YKV-AUD-005; YKV-TTS-009 H2c aspect; YKV-TTS-006 supporting memory measurement; wake-arena estimate is not WAKE acceptance | Memory report: achieved ring capacity/placement, no concurrent TLS, bounded TTS playback, wake-arena estimate, heap floor | NOT EXECUTED | NOT MEASURED — H1 100 ms buffer is not product memory evidence. Section 2.3 separates setup mocks from H4 acceptance. |
| **H3** | YKV-STT-001–008 | Direct STT, multipart/`Content-Length`, error IDs, empty transcript, WER table | BLOCKED | NOT MEASURED — no STT address/identity/credential; no mock run; H1 not closed. |
| **H3b** | YKV-WAKE-001–006 | English model/licence recorded, FAR/FRR table, no wake during playback | NOT EXECUTED | NOT MEASURED. |
| **H4** | YKV-NET-005; YKV-AUD-008; YKV-TTS-001–008; YKV-TTS-009 (H4 aspect); **YKV-LLM001–009**; YKV-SYS-001–006; YKV-WAKE-001/006 | 10/10 quiet-room turns, cancel/no-speech, mic off during playback, latency table; `H4-CONTRACT-CHAIN` additionally records no overlapping external TLS sessions | BLOCKED | NOT MEASURED — no wake/model, direct-LLM product runtime, turn engine, upstream configuration or accepted H1 amplifier path. Ten prior `YKV-OC-*` entries remain retired in section 2.4, not counted here. `H2C-MEM-001` and the H4 chain observation separately own the two aspects of `TTS-009`. |
| **H5** | YKV-SYS-003/004; **YKV-LLM007**; YKV-TTS-009; cross-cutting resilience; planned direct LLM upstream restart | One-hour soak, fault matrix, next-turn recovery, heap/TLS trend, no secret in logs | BLOCKED | NOT MEASURED — no operating product path. The restart scope is the configured direct LLM upstream, not the retired OpenClaw gateway. |

## 5. Captive-portal coverage map

`YKV-PRV-003` requires Android, iOS and Windows records, or the documented fallback. A successful
probe redirect on one client is not universal captive-portal proof.

| Test | Platform | Required report | Class | Status | Result |
| --- | --- | --- | --- | --- | --- |
| H2A-CAP-ANDROID | Android, version/browser recorded | Join, automatic prompt vs fallback, save outcome, redacted artifacts | NETWORK-HIL | NOT EXECUTED | NOT MEASURED |
| H2A-CAP-IOS | iOS/iPadOS, version/browser recorded | Captive sheet/browser, fallback, save outcome, redacted artifacts | NETWORK-HIL | NOT EXECUTED | NOT MEASURED |
| H2A-CAP-WINDOWS | Windows 10/11, version/browser recorded | NCSI/browser prompt, fallback, save outcome, redacted artifacts | NETWORK-HIL | NOT EXECUTED | NOT MEASURED |

## 6. H1 recorded evidence and prohibited substitutions

The detailed evidence disposition is in [h1-evidence-summary.md](h1-evidence-summary.md).

| H1 item | Current disposition | Limit |
| --- | --- | --- |
| Bounded device capture | All sixteen corrected-assembly operations (ten speech + six deterministic tone) have ten ordered CRC-valid blocks: real serial transport PASS; image `AEB08F61...4A7` | `10 × 3,840 = 38,400` bytes nominal raw 100 ms; host overflow 0, workers closed, terminal `esp_error=0`. This does not prove physical I2S timing, meaningful PCM, origin, intelligibility or physical slot map. Read-return timestamps are not DMA-edge timing. Those sixteen captures preceded the separate tone-only A/B image flash; no microphone capture followed it. |
| Microphone physical path | **PARTIAL / NOT ACCEPTED** (`H1-MICIND-002`): corrected-assembly ten-run speech plus six-run deterministic tone series executed | Quiet 1 kHz amplitude about 1.7e-5…3.6e-5 versus 0.00276…0.00467 during stimulus; readonly last-30 ms cross-check strongly confirms raw association. Common first-60 ms content and similar slot responses mean physical pickup is not distinguished from coupling. No per-microphone map or known-token intelligible WAV. Procedure-limited short-tone ASR output is unused. |
| Tone software gate | **PASS for authorized image `D1B03A99...CBCBCD`; earlier image stays FAIL** | New enabled/disabled pair (`01/02`) each has 307/307 writes, 0 active queue events, amp 1/1 versus 0/0, terminal success, safe amplifier-off request and zero host overflow. A later idle event is retained as `all_count=1`, `last_word=0`, `first_event=311 stage=4`; it is not reported as zero or moved into the active count only to manufacture success. The original `AEB08F61...4A7` four runs retain one active-marker event each. This single A/B pair is neither a 10-run reliability test nor a physical-underrun measurement. |
| Physical tone/amplifier | **Bounded speaker A/B PASS including queue/cleanup; H1 active-level prerequisite remains PARTIAL** | Authorized pair 01/02 (image `D1B03A99...CBCBCD`) has measured 2.9 s enabled / zero disabled host windows, no clipped host samples, 307/307 writes, **0 active queue events** and a safe off request. Separate host clock windows need not total exactly 3 s for a nominal 3 s device tone. The older exact-3-s helper flag is withdrawn as an extra-criterion defect, not erased from the v1 artifact. No actual voltage, absolute room silence or underrun measurement; see `YKV-HW-008` and the diagnosis. |
| Electrical DMM | NOT MEASURED — sponsor waiver; separate unpowered continuity-checker operator report | Operator explicitly reported continuity cross-check and no external 5 V, with no numeric resistance, per-route checker results or voltage. Do not describe it as a DMM pass. |

A serial log, ESP-IDF error number, ELF/build hash, build counter, DMA count, GPIO readback or
write counter is **not** physical audio, speaker output, microphone input, or an electrical
measurement. Conversely, missing acoustic evidence does not convert the valid ten-block serial
integrity result into a serial transport failure.

At this matrix's original H1 snapshot, no STT, TTS or direct-LLM product request had been made;
the then-retired v1.4 Gateway contract had no request either. Service settings and product runtime
were unavailable **in that dated evidence set**. They are now implemented, configured and accepted
through the OpenClaw `/v1/chat/completions` channel by the end user; no secret is added here. An
open local model
was downloaded explicitly for a standalone offline probe. It processed only 100 ms tone/quiet
fragments and omitted an explicit rate conversion to the model input; its no-text result is
**procedure-limited and never quoted as intelligibility**. No service transcript exists.
Development mocks may later prove labelled client behaviour only; they cannot close a real-upstream
requirement.

## 7. Historical unpopulated metric template

These remain unpopulated in the original formal metric template until supplied by an actual run
report. This is **not an outstanding product-implementation list** after operator acceptance;
the declaration creates no numerical measurements:

| Area | Required fields |
| --- | --- |
| Raw/device capture | sample rate/channel/slot description; block bytes/duration; sequence/CRC; transfer time; zero/peak/RMS/clipping/DC per slot; observed bit placement; physical microphone response |
| Converted audio | 16 kHz mono s16le rate; UART payload rate; duration; missing/duplicate frames; longest gap; queue high-water; alias/filter observations |
| Speaker/amplifier | sine frequency/duration; acoustic start/stop; buffer underruns; enable/disable timestamps; idle/error acoustic outcome. DMM-waived electrical fields remain NOT MEASURED; any different instrument/scope requires separate approved requirements change |
| Provisioning | AP-ready time; captive prompt/fallback per client; save success/failure; reboot persistence; interrupted-save result; mDNS resolution; BOOT hold/reset outcome |
| Upstreams | stage timings; status classes; timeouts; `Content-Length`/body bytes; response format/length; retry/backoff; next-turn result; sanitized provider labels |
| Security | scan scope/findings; no secret portal readback; bounded-input/robustness outcomes; TLS negative outcome each case; no-plaintext fallback; no secret in logs/evidence. Portal auth/CSRF testing is out of scope under `YKV-SEC-004`. |
| Wake/E2E | attempts/detections/misses/false activations; detection latency; E2E count; stage/P50/P95; early truncation; missing PCM; transcript disposition |
| Memory/soak | minimum/lifetime heap; largest block; buffer watermark; allocation failures; TLS handshakes; resets/watchdogs/disconnects; turn timeline; one-hour trend |

No WER, FAR/FRR, early-truncation, missing-segment, P50/P95, RAM-peak, leak or one-hour-stability
value exists in this baseline.

## 8. Withdrawn traces and non-goals

The following do not close any row above:

- Protocol A WebSocket/VS01 framing, sequence resumption, bearer handshake, server
  HELLO/WELCOME/AUDIO handling, or Python session/adapter tests;
- a Yankivo Python backend, proxy, bridge or database deployed as a runtime component;
- a host mock/parser success labelled as physical microphone, speaker, GPIO or electrical proof;
- continuous raw 48 kHz stereo 32-bit audio over a 1.5 Mbaud 8-N-1 UART;
- a DMM/safety claim derived from the waiver, visual inspection, firmware logs or GPIO readback;
- universal captive-portal/mDNS support from one unrecorded client;
- device factory reset presented as provider-side credential revocation;
- development-mock results presented as real STT/TTS/LLM/TLS contract evidence;
- a serial counter, ELF/build hash or build counter presented as audible audio or an electrical
  measurement.

The requirement authority and wording, hardware, host system audio settings and ignore rules are
unchanged by this traceability update. The separately authorized firmware change is the single
tail-write/polling-order A/B with one new flashed image and one executed enabled/disabled pair;
temporary host capture/analysis tooling does not change product runtime or the wire contract.

## 9. First-setup implementation note (2026-12-16)

Schema-3 first-setup provisioning code was added to the firmware tree: strict Wi-Fi-only stage input,
staged record validation, separate CRC-protected `attempt` verification marker, boot-time APSTA
join validation with recovery AP retained on failure, UDP/53 captive DNS + probe-path redirects,
bounded Wi-Fi scan (`/api/wifi/scan`), secret-free diagnostics (`/api/diagnostics`) and embedded
portal asset hygiene. Host-unit tests cover the pure helpers, LLM test-panel config validation
and secret-free public JSON, and portal markup (GCC 16.2.0, unsanitized, 7/7 suites PASS on
2026-12-16). ESP-IDF v5.4.1 `idf.py build` (MinSizeRel, LTO) completed on 2026-12-16 with
`yankivo.bin` = 0xFEB60 bytes, fitting the fixed 0x100000-byte factory partition with 0x14A0
bytes free after gzip-compressing the embedded portal asset, switching the embedded CA bundle
to the common
subset and keeping linker-fragment `(noflash)` objects non-LTO so cache-disabled code stays in
IRAM. The portal `wifi.device_name` value is set via `esp_netif_set_hostname()` on the STA and
AP netifs before Wi-Fi start (and used for mDNS), replacing the IDF default `espressif`
hostname. A boot smoke on the flashed device reached `app_main`, logged setup AP startup at
`http://192.168.4.1`, and the open `yankivo-setup` SSID appeared in a Windows WLAN scan.
Captive portal fixes on 2026-12-16: the HTTP wildcard handler needed
`configuration.uri_match_fn = httpd_uri_match_wildcard` (otherwise probe paths received 404
JSON instead of a redirect), setup DHCP now advertises option 114 `http://192.168.4.1/` with
DNS `192.168.4.1`, and DNS replies with NOERROR/NODATA for non-A IN types. A Windows PC joined
the AP and received `192.168.4.2` with gateway/DNS `192.168.4.1`; DNS A returned
`192.168.4.1`, AAAA returned NODATA, Windows/Android/Apple probe HTTP paths returned
`302 Found` to `http://192.168.4.1/`, `/` returned the gzip-served portal (200) and unknown
`/api/*` returned JSON 404. This proves compilation/link/partition fit, boot/AP visibility and
command-level DHCP/DNS/HTTP probe responses only; it does not confirm an OS auto-opened its
captive-portal UI. `audio_init()` still returns `ESP_ERR_NO_MEM` (257) because its 192044-byte
contiguous arena is larger than the largest internal free block, so turn/wake are not started;
portal startup is independent of audio initialization. Matrix rows for PRV/UI/NET/CFG stay
**NOT EXECUTED** because no Android/iOS/Windows captive prompt UI, real scan/join, NVS reboot,
BOOT30 or mDNS device run has been performed. This note does not turn host-unit, build,
boot-smoke or probe results into H2a PASS.

LLM test panel increment (2026-12-16): the portal now has a separate LLM test panel for an
OpenAI-compatible `/v1` endpoint with base URL, model id, timeout, dedicated full
`Authorization: <value>` line, up to 8 custom headers excluding `Authorization`, prompt input and
a separate response `div`. Endpoint configuration is stored as plaintext JSON in the dedicated
`nvs_test` partition (`testcfg` namespace, `llmtest` key; old `appcfg` test records are not
migrated and factory reset erases the partition). `GET /api/llm-test/config`
returns header names and configured state but never header values; POST with an empty value
retains that named stored secret; managed headers and CR/LF values are rejected, and the portal
UI rejects `Authorization` in custom-header rows. `POST /api/llm-test/request` proxies to
`{base_url}/chat/completions` with `stream:false`, custom headers and CA bundle validation;
`DELETE /api/llm-test/config` clears the record. Host-unit tests cover config validation,
secret-free public JSON, prompt parsing and JSON/SSE answer extraction (7/7 suites at that
increment). The test-panel reader accepts both a
normal JSON completion and an OpenAI-compatible SSE stream (`text/event-stream`, `data: {...}`,
`data: [DONE]`) even when a provider streams despite `stream:false`; SSE is consumed
incrementally without retaining the raw stream, and 2xx parse failures are reported as
`invalid_response` instead of a misleading upstream HTTP status. Live LAN checks through the
device surfaced HTTP 401 for a deliberate fake token, and a configured authorized endpoint
returned a real model completion (`ok:true`, HTTP 200). This is command-level LLM test-panel
evidence only; full product STT/turn/TTS upstream acceptance remains **NOT EXECUTED**. The
embedded portal asset is gzip-compressed at CMake configure time (~7.5 KiB / 7688 bytes vs 27504
raw) and served with `Content-Encoding: gzip`; the rebuilt `yankivo.bin` = 0xFF7F0 bytes leaves
0x0810 bytes free in the fixed 1 MiB partition.

TTS test panel increment (2026-12-16): the portal now has a sibling TTS fieldset with base URL,
model, voice id, timeout, dedicated full `Authorization: <value>` line, up to 8 custom headers
excluding `Authorization`, request textarea, and a playable `<audio controls>` result. Endpoint
configuration is stored as plaintext JSON in the shared `nvs`/`testcfg` store under
`ttstest`; GET returns header names only and no values.
`POST /api/tts-test/request` accepts `{"input":"..."}` with no fixed character cap (limited only by the 24 KiB request-body/heap budget; TTS input is not rewritten on-device and, since the 2026-12-27 long-answer increment, is sent complete in one streaming provider request; the former ~180-scalar sentence pieces introduced provider waits between pieces), calls
`{base_url}/audio/speech` with the saved custom headers and CA validation, and streams the
incremental chunked WAV response to the browser via `httpd_resp_send_chunk` (RIFF/WAVE prefix
verified before headers; the full audio is not buffered on the device). Non-2xx upstream status
maps to `upstream_status`; a malformed 2xx body maps to `invalid_response`. The LLM panel copies
its response text into the TTS input, and the TTS panel can send the LLM response directly and
play the returned audio. Host-unit tests cover TTS voice-id validation, secret-free public JSON
with voice id, uncapped TTS prompt acceptance and dynamic TTS chunk request sizing (9/9 suites PASS, GCC 16.2.0 unsanitized). A
local LAN chunked-WAV mock through the flashed device returned `200 audio/wav` byte-identical to
the mock WAV, forwarded the saved `Authorization` header, and rejected a fresh config missing
`voice_id`. A streaming stall seen when an upstream TTS response and the browser chunked download
ran concurrently on the portal task was traced to the default 5760-byte lwIP TCP buffers; after
raising the lwIP TCP send window/buffers (16384), receive mailbox (16) and Wi-Fi dynamic RX buffers
(16), setting `TCP_NODELAY` on the streaming response socket, coalescing writes to 4096 bytes,
limiting `httpd` open sockets to 4 (reserving lwIP sockets for outbound clients) and disabling
Wi-Fi modem power save, fast 2 MiB mock (3/3), paced 5 ms/chunk 1 MiB mock (2/2) and paced
512 B/25 ms 1 MiB mock runs completed byte-identical without stalling. Live command-level TTS
test-panel requests through the device to the configured real provider returned HTTP 200 with a
169004-byte RIFF/WAVE body in 10.9 s and a full 2672684-byte RIFF/WAVE body; the saved
`Authorization` header name was retained (value never read back). Browser playback: after adding
`media-src 'self' blob:` to the portal CSP (previously `default-src 'none'` blocked the blob audio
URL and left the native player at 0:00 / 0:00 with play disabled) and validating RIFF/data lengths
before creating the blob URL, headless Chrome checks against a local mock WAV and the real
provider reached `readyState=4`, positive duration and `play()` success. These are local mock and
command-level test-panel observations only; full product STT/turn/TTS REAL-UPSTREAM acceptance
remains **NOT EXECUTED**.

Voice HAT hardware-playback increment (2026-12-16): the TTS fieldset now has a **Voice HAT'ten
oynat** button that uploads the received WAV blob to `POST /api/tts-test/play` (audio/wav, bounded
at 8 MiB). The device parses RIFF/fmt/data incrementally with a streaming WAV decoder (arbitrary
byte boundaries, no full-audio buffer), emits 48 kHz 32-bit stereo I2S frames and plays them via
`audio_playback_start/write/finish` to the MAX98357 path. `audio_init()` now treats the 192 KiB
capture arena as optional so playback initializes even when that contiguous block is unavailable;
capture/turn remain gated on the arena. Host test `test_wav_stream_chunked` verifies chunked
streaming output matches `ykv_wav_play_blocks` byte-for-byte (7/7 suites PASS, GCC 16.2.0
unsanitized). On the flashed device a 48044-byte 0.5 s mock WAV upload returned
`{"ok":true,"bytes":48044,"samples":24000}` in 0.65 s, truncated WAV returned `400 invalid_wav`,
and wrong Content-Type returned `415 wav_required`; headless Chrome sent the real 92204-byte TTS
response and reported "Ses yanıtı Voice HAT üzerinden oynatıldı." This is command-level
test-panel transport/software evidence only; no acoustic SPL measurement or full product
STT/turn/TTS acceptance is claimed.

Voice HAT playback buffering increment (2026-12-17): the historical `partitions.csv` assigned
the app `0x10000`/`0x1C0000` and `model` `0x1D0000`/`0x20000` (64 KiB tail free; current layout
is `factory` `0x10000`/`0x190000`, `model` `0x1A0000`/`0x20000`, `nvs_test` `0x1C0000`/`0x40000`);
`yankivo.bin` was `0x1001e0` bytes (43% of the historical app slot free). `POST /api/tts-test/play` buffers received WAV bytes
in a 96 KiB stream buffer filled in 4 KiB chunks by the HTTP worker; a decode task (`ykv_ttsdec`,
priority 18, stack 5120, 1024-byte decode buffer) primes 94208 bytes (~0.98 s of 48 kHz mono S16)
before the first I2S write and then decodes and writes synchronously through
`audio_playback_write` (no second PCM ring). `audio_playback_finish` emits one telemetry line
`TTS-PLAY: ms=<wall> dma_ovf=<underrun events> result=<err>` with `dma_ovf` sampled before
`product_stop_audio`. Host tests remain 7/7 PASS. On the flashed device three consecutive `curl`
uploads of the real 1,274,924-byte WAV returned `{"ok":true,"bytes":1274924,"samples":637440}`
with `TTS-PLAY: ms=13263 dma_ovf=0 result=0` (cold boot included), and five
`/api/tts-test/request` runs returned the full 1,274,924 bytes after the earlier lwIP tuning
(window 32768, recv mailbox 25, `TCP_WND_UPDATE_THRESHOLD=1`) was reverted to the committed
16384/16 values; with that tuning downstream sends failed with
`httpd_sock_err: error in send : 11` after 20072 bytes. Known limitation: with the real browser
upload the device receive buffer occasionally empties for 0.25-1.4 s because the sender is held on
a zero TCP window and waits for its persist probe, producing brief silence (`auto_clear_after_cb`)
and `dma_ovf` up to 241 in some headless-Chrome runs while other runs report `dma_ovf=0`; raw
upload without playback sustains 250-450 kB/s, so this is a zero-window stall rather than link
capacity. Reducing the upload rate (client-side 24 kHz downmix, or mu-law) was evaluated and
deferred. No acoustic measurement exists; full product STT/turn/TTS REAL-UPSTREAM acceptance
remains **NOT EXECUTED**.

STT test-panel increment (2026-12-17): the portal adds a separate `STT test paneli` fieldset
(base URL, model, language, timeout, dedicated full `Authorization: <value>` line, up to 8
custom headers excluding `Authorization`) stored in the shared `nvs`/`testcfg` store under `stttest`; GET exposes
header names only and empty POST values retain stored secrets. The shared test-panel record
carries `language` (default `tr`). Timeout is a positive integer seconds value in the stored
16-bit field (1-65535 s, default 30 s) for panel/POST, stored records and schema-4 `appcfg`;
the portal timeout inputs have no HTML min/max attributes and do not clamp loaded values. Browser microphone capture uses
`MediaRecorder` + Web Audio decode, converts to 16 kHz mono 16-bit WAV (max 30 s), and POSTs it
as `audio/wav` (44 bytes to 1 MiB) to `/api/stt-test/request`; the device validates RIFF/WAVE
and streams the WAV in chunks into multipart/form-data to `{base_url}/audio/transcriptions`
(`model`, `language`, `response_format=json`, `temperature=0`, `turn.wav`) without buffering
the recording, returning `{"ok":true,"status":200,"text":"..."}` for display in `#stt-response`
(error mapping: `sta_down`, `not_configured`, `upstream_status`, `invalid_response`,
`request_failed`, `invalid_wav`, `too_large`). Host tests: 7/7 PASS (GCC 16.2.0 unsanitized),
including language validation, secret-free public JSON, and multipart prefix construction.
Firmware `idf.py build` succeeds (`yankivo.bin` = `0x101120`, 43% app slot free). This increment
was not flashed or run on the device: COM7 was unavailable and the device was unreachable, so
there is no live STT request, browser microphone recording, or upstream-provider evidence for
it. Browser microphone capture additionally requires a secure context (HTTPS or localhost) and
is unavailable from the plain-HTTP LAN portal. These are HOST-UNIT/build results only; full
product STT/turn/TTS REAL-UPSTREAM acceptance remains **NOT EXECUTED**.

RAM-trim and STT transport increment (2026-12-17): this build trims product RAM/feature scope and
fixes two defects found while exercising the STT test panel on the device.

- Wi-Fi/network: `CONFIG_BT_ENABLED=n`, `CONFIG_LWIP_IPV6=n`, WPA3-SAE/OWE/Enterprise off. The
  setup-AP DNS option had to become IPv4-only (`dns.ip.type = ESP_IPADDR_TYPE_V4` before
  `IP_ADDR4(&dns.ip.u_addr.ip4, ...)`) because `IP_ADDR4` no longer accepted the union member once
  IPv6 was compiled out. Static RX buffers are 3, dynamic RX 16 (kept for the concurrent TTS
  browser-download/outbound-read pattern), dynamic TX 16, static RX management buffers off with
  4 dynamic management buffers, `MGMT_SBUF_NUM=16`, DHCP server 2 stations, `LWIP_MAX_SOCKETS=10`,
  mDNS limited to one interface/service with console CLI and browse disabled.
- HTTP server: `CONFIG_HTTPD_MAX_REQ_HDR_LEN=1024` (Chrome's client-hint/Sec-Fetch request
  headers exceed the 512-byte default, which made esp_http_server answer every portal request with
  HTTP 400) and `CONFIG_HTTPD_MAX_URI_LEN=256`.
- Task stacks: main 3072, esp_timer 2048, system-event 2048, idle 1024; mDNS task 2048.
- `init_test_client()` no longer takes the unused `allow_insecure_http` flag (the URL is validated
  before the call), so the production file compiles warning-free under `-Werror` in the host
  harness.
- Latent STT defect fixed: `ykv_stt_test_transcribe()` passed `"application/json"` as the
  request `Content-Type` and the multipart content type as `Accept`. Every real multipart upload
  therefore declared a JSON body while sending form data. The arguments are now
  `content_type, "application/json"`, and the new host target `test_llm_client_transport`
  compiles the production function against a mocked `esp_http_client` to assert both header
  values, the streamed body length, the upstream status mapping and audio-read failure handling.
  Host suites are now 8/8 PASS (GCC 16.2.0); the other seven suites are unchanged.
- Build: `yankivo.bin` = `0xf27e0` bytes (46% of the 0x1c0000 app slot free). Serial boot reports
  `Free heap: 172792; largest: 110592`; `free_heap` in `/api/diagnostics` is 164-168 KiB while
  the portal, mDNS and Wi-Fi are up. The 192044-byte capture arena still cannot be allocated
  (`largest: 110592`), so turn/wake device microphones remain unavailable.
- LwIP streaming values required by the earlier TTS work are unchanged: `TCP_SND_BUF_DEFAULT` and
  `TCP_WND_DEFAULT` 16384, `TCPIP_RECVMBOX_SIZE`/`TCP_RECVMBOX_SIZE` 16.

STT transport evidence on the flashed device (2026-12-17):

- LAN mock (`http://192.168.2.114:18082/v1`, raw socket server, no provider): 4096-, 16384- and
  40960-byte WAV bodies all returned `{"ok":true,"status":200,"text":"raw mock"}` in 0.23 s,
  0.40 s and 0.79 s; the 41,426-byte multipart body arrived complete in 0.57 s.
- Real upstream (`http://192.168.2.10:5151/v1`, `openai/whisper-large-v3`, `language=tr`,
  stored `Authorization` header preserved by posting an empty value): two `curl` uploads of a
  1.29 s 16 kHz mono `sentence.wav` (41,402 bytes) returned `{"ok":true,"status":200,"text":"
  Merhaba."}` in 9.82 s (first, cold) and 2.68 s (repeat). On the committed build
  (`firmware_version` `bac6f20`) a 3.7 s Windows SAPI WAV (161,846 bytes) returned
  `{"ok":true,"status":200,"text":" Merhaba, bu laden bir SES testidir."}` in 3.35 s; the
  misrecognised words are synthetic-voice quality, not a transport error. No transcript, URL or
  header value is logged by the firmware.
- Earlier 40 KB uploads stalled at ~10,240 bytes with `ESP_ERR_HTTP_WRITE_DATA` on the device and
  TCP connect attempts sometimes expired after 10 s. Repeated runs showed this was a Wi-Fi path
  problem, not a buffer-size problem: with the laptop moved from the 5 GHz `bride` BSSID to the
  same 2.4 GHz AP as the device (RSSI -67..-84, RTT 18-330 ms), the same 41 KB multipart upload
  completed in under 0.6 s at the mock and the real provider request succeeded. No further
  dynamic TX buffer increase was retained.
- Known limitation (accepted for the trusted-LAN Phase 1 scope): the STT handler connects to the
  upstream before consuming the browser upload, so an unreachable upstream can hold one of the
  four `httpd` sockets until `timeout_s` expires (panel/POST and stored records: positive integer
  1-65535 s).
- Browser microphone capture was not re-exercised in this increment; it still requires a secure
  context (HTTPS or `http://localhost`), so the plain-HTTP LAN portal cannot record. These are
  command-level device transport/upstream observations. No acoustic measurement exists, and full
  product STT/turn/TTS REAL-UPSTREAM acceptance remains **NOT EXECUTED**.

Device-microphone STT increment (2026-12-17): the STT test panel gained a second action,
`Voice HAT mikrofonundan kaydet (slot 0)`, next to the browser recorder. It needs no secure
context and therefore also works from the plain-HTTP LAN portal.

- New endpoint `POST /api/stt-test/record` (no request body) loads the stored `stttest` record,
  refuses with `sta_down`/`not_configured` exactly like `/api/stt-test/request`, and then captures
  mono PCM16 at the driver's 16 kHz output rate through `audio_product_capture_pcm()` with
  slot `0`. Because the 192 KiB boot arena does not fit, each request allocates its own
  WAV buffer: 3 s (96,000 PCM bytes) first, retried at 500 ms steps down to 1 s while malloc
  fails. The buffer is zeroed and freed before the JSON response is sent, and a single serial
  line reports duration, captured bytes, peak and mean absolute amplitude plus the capture result
  so a silent or dead microphone path is distinguishable from a transport failure.
- The recording is wrapped with `ykv_wav_write_header()` and handed to the same
  `ykv_stt_test_transcribe()` path as the browser upload through a memory reader, so model,
  language, timeout, stored `Authorization` value and the `upstream_status`/`invalid_response`/
  `request_failed` error mapping are shared. Success returns
  `{"ok":true,"status":200,"ms":<record_ms>,"text":"..."}`.
- Only one capture can run at a time: the audio session mutex serialises this endpoint with
  playback, so a second press waits instead of interleaving I2S traffic.
- Evidence on the flashed device (`firmware_version` `7502972-dirty`, real upstream
  `http://192.168.2.10:5151/v1`, `openai/whisper-large-v3`, `tr`): capture always reported
  `captured=96000 result=0`, and five of six `curl`-triggered requests returned
  `{"ok":true,"status":200,"ms":3000,...}` in 5.5-6.7 s with short Turkish transcriptions
  (`" Evet."` three times, `" Tamam."`, `" ne gerekli? E-kitabı"`); the one failure was a 502
  `request_failed` after 6.2 s on the same flaky Wi-Fi path described above. Numeric levels were
  `peak=1961 mean=89` and `peak=2077 mean=59` on a quiet room, i.e. a weak but non-zero signal.
- Limits: a 3 s capture adds ~3 s to the request and holds one of the four `httpd` sockets for the
  whole capture-plus-upstream window; the level telemetry has not yet been paired with a
  deliberate voice stimulus, so microphone gain, slot mapping and intelligibility remain open H1
  questions. These are command-level observations only; no acoustic measurement exists and full
  product STT/turn/TTS REAL-UPSTREAM acceptance remains **NOT EXECUTED**.

Stoppable device recording and portal freeze fix (2026-12-17): the device button blocked in the
single-threaded HTTP server task for the whole capture plus provider round trip (up to `timeout_s`),
so the page could not be used while a recording or transcription was in flight and the recording
could not be stopped early.

- New routes `POST /api/stt-test/record/start` (202, config validated up front, arena allocated and
  a 12288-byte-stack worker task created), `POST /api/stt-test/record/stop` (202, sets the stop
  flag; 409 `not_recording` when nothing is capturing) and `GET /api/stt-test/record/status`
  (`capturing`/`transcribing`/`done`/`error`/`idle`). `POST /api/stt-test/record` is gone.
- `audio_product_capture_pcm()` takes a `volatile const bool *stop`; the loop checks it before each
  10 ms block, so a stop ends the capture at the last stolen block. Recordings shorter than
  100 ms of PCM fail with `too_short`; otherwise the actual captured length is what gets uploaded
  and reported as `ms`.
- The panel button toggles: the first press starts and changes the label to
  `Kaydı durdur ve gönder`, the second press stops early; the page polls the status route every
  400 ms, fills `#stt-response` exactly like the browser flow, and treats an `error` state with
  the same messages. A page reload reattaches to a recording in progress.
- Heap corruption fixed in `ykv_stt_test_transcribe()`: the response buffer was moved to a
  dedicated `YKV_STT_RESPONSE_MAX` (8 KiB, because the 16 KiB LLM cap did not fit beside the
  capture arena and failed with `ESP_ERR_NO_MEM`) while the wipe still used the 16 KiB size,
  writing 8 KiB past the buffer. Sporadic reboots during earlier STT runs (including a 117 KiB
  browser upload) matched this overflow; after the fix a 117,536-byte upload returns
  `{"ok":true,"status":200,"text":" Merhaba, Kisa Test."}` in 4.2 s and the device stays up.
- Device evidence (`firmware_version` `6a42285-dirty`, real upstream): `start` returned 202 in
  0.10-0.20 s; `/api/diagnostics` answered in 0.09-0.19 s while capturing (previously blocked for
  the whole request); stop at ~1.3 s produced `{"state":"done","ok":true,"status":200,"ms":1330,
  "text":" ..."}`; a second stop returned 409 `not_recording`; an untouched capture auto-stopped at
  3000 ms with `"ms":3000`; three consecutive auto-stop runs all ended `done`. Heap during capture
  was ~48 KiB free (96 KiB arena plus 12 KiB task stack).
- Host suites remain 8/8 PASS. These are command-level results only; no acoustic measurement
  exists and full product STT/turn/TTS REAL-UPSTREAM acceptance remains **NOT EXECUTED**.

Streaming device capture with a silence-based end (2026-12-17): the 3 s device recording was bounded
by a contiguous 96 KiB capture arena, so the recording length was a RAM limit rather than a speech
limit. The panel now streams the Voice HAT slot 0 capture to the provider while it records.

- `ykv_wav_write_streaming_header()` writes a 44-byte header whose RIFF and `data` sizes are
  `0xFFFFFFFF` (the conventional "read to EOF" marker). `ykv_stt_test_transcribe_stream()` sends the
  same three text parts and closing boundary as the buffered call, but opens with
  `esp_http_client_open(client, -1)` (chunked) and frames every write itself as
  `%x\r\n<payload>\r\n` plus a final `0\r\n\r\n`, because in ESP-IDF v5.4.1
  `esp_http_client_write()` does not frame chunked request bodies. The buffered
  `ykv_stt_test_transcribe()` stays in use for the browser path, which has a real WAV header.
- `portal_server.c` runs two workers per recording, both with 12288-byte stacks. The capture task
  pushes each 10 ms block into a 40 KiB byte ring (one producer, one consumer, a short mutex around
  the copies, because the I2S RX DMA holds only ~40 ms) and a network task one priority step lower
  drains it in 2 KiB pulls into the chunked upload. A full ring drops the block and counts it in
  `dropped`; the recording still uploads.
- End of recording: the VAD compares the mean absolute level of every 10 ms block against an
  adaptive noise floor. Speech starts after five consecutive blocks above `max(130, 2*noise)` (or a
  peak above 1500), ends after 900 ms without an active block, and a capture with fewer than 200 ms
  of voiced blocks is reported as `no_speech` instead of being sent. Without any speech the capture
  is abandoned at 6 s (`no_speech`), the hard cap is 30 s, and the page button still ends and sends
  immediately. Recordings under 100 ms of PCM fail as `too_short` without opening a request.
- `capturing` status reports `elapsed_ms`, `speech` and `dropped`; the error state reports
  `no_speech`. The page shows the elapsed seconds with a "konuşma algılandı / bekleniyor" note and
  keeps the stop button working.

Device evidence (`firmware_version` `b406f21-dirty`, real upstream `http://192.168.2.10:5151/v1`):

- Silent room, untouched: `start` returned 202 in 0.15 s; `capturing` reported `elapsed_ms=670`,
  `speech=false`, `dropped=0`; the run ended `no_speech` at 6.35 s with `"ms":6000`; serial logged
  `STT-REC: ms=6000 captured=192000 peak=68 level_max=57 noise=1 speech=0 dropped=0 ended=2
  result=0`, i.e. 192,000 PCM bytes were streamed and drained with no ring loss.
- Manual stop at 1.5 s in the same room: stop returned 202 in 0.08 s, `transcribing ms=1570
  captured=50240`, then `done status=200`; serial logged `captured=50240 ... dropped=0`. The
  provider accepted the chunked body and the `0xFFFFFFFF` header and answered 200; the text it
  returned for the silent clip (`" Altyazı M.K."`) is a provider hallucination, not a transcript.
- `/api/diagnostics` answered in 0.10-0.12 s and status polls in 0.06-0.09 s while a capture and
  its upload were in flight; free heap was ~80 KiB during the run and returned to ~164 KiB after.
- The first build of this increment did not skip the input turn-on transient: in a silent room the
  opening blocks logged `peak=594 level_max=391`, the transient was taken for speech, and a 1030 ms
  silent clip was uploaded and "transcribed". The 150 ms warm-up, five-block onset and 200 ms
  voiced minimum above are the fix; the same room now reports `peak=68 level_max=57`.
- Host suites remain 8/8 PASS. `test_llm_client_transport` now decodes the chunked body (hex length
  with CRLF framing and a zero terminating chunk) and asserts the multipart text parts, the
  `0xFFFFFFFF` size bytes in the streaming header and the closing boundary.
- Limits: speech onset and the silence end have only been exercised against room silence by this
  agent; no deliberate voice stimulus was available, so a real-speech auto-end is the operator's
  browser test and not an executed acceptance result. A 30 s body was not sent. These are
  command-level observations only; no acoustic measurement exists and full product STT/turn/TTS
  REAL-UPSTREAM acceptance remains **NOT EXECUTED**.

## Increment 2026-12-17: configurable silence end, extra request fields, TTS pieces

These notes are **HOST-UNIT** and **NETWORK-HIL** development evidence. They do not close any
requirement that names REAL-UPSTREAM or ACOUSTIC, and the full product STT/turn/TTS loop remains
**NOT EXECUTED**.

- **Silence end is a setting.** The STT panel ends a capture after `silence_ms` without an active
  block instead of a hard-coded 900 ms. The value lives with the STT test config in NVS, defaults to
  600 ms and is accepted only in 300-2000 ms; a stored value outside that window falls back to the
  default. 600 ms sits inside the published endpointing defaults (OpenAI Realtime ~500 ms, Azure
  ~500 ms, LiveKit 0.5-3.0 s, Deepgram 1000 ms). Device round-trip through `GET/POST
  /api/stt-test/config` returned the stored value unchanged (500 -> 500, 600 -> 600).
- **Extra request fields for LLM, STT and TTS.** Each test config carries up to eight
  `{name,type,value}` records (`string`, `number`, `boolean`, `json`; name <= 48 and value <= 256
  bytes). They are appended to the JSON body with the right cJSON type, or as text parts before the
  file in the STT multipart body. Reserved keys that would change the request contract are rejected:
  `model`, `messages`, `stream`, `input`, `voice`, `file`, `language`, `response_format`, `speed`,
  `temperature`. Because reserved keys are refused and the public config copy never includes header
  values, no secret reaches the panel, a GET response or a log. Device round-trip: two STT extras
  were stored, returned identically, and cleared again.
- **Text preparation (retired VoxCPM2 policy).** The increment initially added an on-device
  VoxCPM2-specific filter that dropped delimiters, Markdown, pictographs, symbols and currency and
  rewrote Turkish number words. That policy has been retired: provider-specific text guidance now
  belongs in the saved LLM system prompt. The device applies only generic transcript hygiene
  (strict UTF-8, one safe line, invisible controls removed, whitespace collapsed) and sends TTS
  input unchanged.
- **Long TTS text is spoken in pieces.** Measured against the configured provider on 2026-12-17:
  120-250 characters return complete audio (120 -> 6.1 s, 200 -> 14.1 s, 250 -> 15.2 s), 300 and
  above stall or return only a tail (917 characters -> 4.64 s, 445,484 bytes, i.e. the end of the
  text). The TTS test path now sends ~180-character sentence pieces and concatenates their PCM behind
  one streaming WAV header. Same text, same device after the change: 917 characters -> 63.36 s,
  6,082,604 bytes; a 159-character text with Markdown, a parenthesized prefix, braces, emoji, `%`,
  `₺`, thousands separators and an ellipsis -> 12.16 s. The panel fills the two placeholder size
  fields once the blob is complete, so the browser element and the device player both accept it.
- Host suites passed at that time; the then-added speech-policy suite was later removed with the
  on-device policy. The firmware image builds and flashes to COM7 without errors.
- Limits: the silence threshold has not been exercised with real speech by this agent, and no audio
  was listened to. The product TTS path still buffers a single provider answer (192 KiB ~ 2 s of
  48 kHz audio) and has not been moved to the piecewise stream yet; that is the next change, not an
  accepted result.

## Increment 2026-12-18: streamed TTS survives drops; "Failed to fetch" explained

- **Reported symptom.** Sending the 314-character / 357-byte Doruk text from the portal TTS test
  panel ended in the browser with a bare `failed to fetch` instead of audio.
- **Mechanism (host reproduction).** When a chunked HTTP response closes without its terminal
  `0\r\n\r\n` chunk, Chrome rejects `response.blob()`/`await fetch()` with exactly
  `TypeError: Failed to fetch` (and `getReader()` with `network error`). This was reproduced against
  a local truncating server (`trunc-server.js` + `trunc-driver.js`), so the browser message was not a
  portal bug: the device had dropped the chunked body mid-stream.
- **Device cause.** Serial log at 1,500,000 baud showed `httpd_sock_err: error in send : 11` while
  `ykv-tts: piece=3 ... forwarded=94208` was streaming. On this LAN (RSSI -70..-80, ping loss spikes
  and 100-300 ms RTT bursts), lwIP with `LWIP_SO_SNDTIMEO=1` treats a non-zero `SO_SNDTIMEO` as
  non-blocking: `send()` returns `EAGAIN` as soon as the 16 KB TCP send buffer is momentarily full,
  and `esp_http_server` treats any negative send return as a fatal response error, so the response
  ended without the terminal chunk.
- **Fix (device).** The TTS test request installs a per-session `httpd_sess_set_send_override` that
  retries `EAGAIN`/`EINTR` with a 20 ms delay inside a 90 s deadline, checks for a closed peer with a
  non-blocking `MSG_PEEK` receive so a navigated-away browser cannot pin the single httpd task, and
  logs `TTS-SEND: waited N ms` only when a stall exceeded 1 s (no payload, URL or header content).
  The override is restored to the default behaviour when the handler returns. The chunked response
  now always ends with the terminal chunk once the WAV header has been sent, so a later provider
  failure still yields a complete (if partial) playable WAV instead of a browser error.
- **Fix (device/provider pipeline).** A TTS piece that fails before any of its PCM is forwarded is
  retried once; after the first PCM byte it is not retried, so the concatenated WAV never repeats or
  corrupts audio. TTS pieces are spawned dynamically from the actual input length (no fixed piece-count cap), each bounded to the provider's measured ~180-scalar piece window.
- **Fix (portal).** The panel's 2 s `/api/diagnostics` poll is skipped while a TTS stream is in
  flight, and `readWavStream()` keeps every received byte with `getReader()`; a dropped connection
  now yields the partial WAV (sizes patched, PCM rounded to an even byte count) with a warning that
  it may be incomplete, instead of a bare fetch failure.
- **Executed evidence (REAL-UPSTREAM, device `192.168.2.117`, firmware `5daa1d8-dirty` with these changes).**
  Host `ctest` 9/9 PASS including the new piece/retry/started-stream cases. Device: three raw HTTP
  probes of the same 314-character text all ended with the terminal chunk (876,633 / 853,545 /
  859,185 bytes; 15.7-41.5 s) and the serial log recorded send waits of 1.4-4.0 s that were absorbed.
  Three driven real-portal runs in headless Chrome completed with a complete WAV blob (857,644 /
  865,836 / 864,300 bytes; 15-45 s) and the log recorded `TTS-SEND: waited 1664 ms` / `1356 ms`;
  one additional run failed to start only because the LAN link was down at that moment (HTTP
  connection timeouts). None of these runs replaced the link: packet loss of 50-80% was observed
  between runs. A 35 s client-side read pause still exceeded the deadline and produced a partial
  WAV by design.
- **Limits.** Audio was not listened to and real spoken STT/turn/TTS remains **NOT EXECUTED**.
  The product (non-test) TTS path still buffers one provider answer and was not changed here. The
  Wi-Fi link quality itself (RSSI ~-72, sporadic loss) is outside this change; the stream now
  tolerates stalls up to the deadline and reports an incomplete result instead of failing hard.

## Increment 2026-12-18 (later): Voice HAT playback accepts the 22.05 kHz piper WAV

- **Reported symptom.** After the browser played the TTS answer, the panel's "Voice HAT'ten oynat"
  button failed with "Ses yanıtı cihaza eksik gönderildi" (`{"error":"transfer_failed"}`, HTTP 400).
- **Cause (measured).** The configured piper voice returns PCM16 mono **22050 Hz** (measured from the
  real device WAV header; 857,644 bytes = 19.45 s, 933,441 output frames). The device WAV decoder
  accepted only 16/24/48 kHz (`ykv_wav_parse` and `ykv_wav_stream_feed` rejected `fmt `), so the
  decode task stopped after the header, the HTTP handler gave up before the body was fully received,
  and `tts_test_play_post` reported that as `transfer_failed` although nothing was lost in transit.
  A synthetic 48 kHz WAV played fine over the same link (300 ms and 3,000 ms, `{"ok":true}`), which
  ruled out the network and the receive path.
- **Fix (decoder).** Both decoders accept PCM16 mono/stereo 8-96 kHz. Rates that divide 48 kHz
  (16/24/48) keep exact integer repetition; other rates (22.05, 44.1, ...) use a Q32 phase
  accumulator with linear interpolation to 48 kHz, identical in `ykv_wav_play_blocks` and the
  streaming `ykv_wav_stream_feed` (host test compares the two byte for byte on a 2205-frame 22.05 kHz
  WAV, mono and stereo). `ykv_wav_parse`'s byte-rate consistency check is unchanged.
- **Fix (teardown).** Interpolated audio does not end on a 10 ms (3840-byte) DMA block boundary.
  Writing the end-marker block at a partial offset split it across two DMA descriptors, `dma_sent`
  never matched the marker, and `product_stop_audio()` returned `ESP_ERR_TIMEOUT` (263) — the UI
  showed `audio_failed` even though the PCM had played. `product_write_block()` now tracks the
  write offset and teardown first pads the partial block with silence so the marker and final
  silence start on descriptor boundaries. Diagnostic logs added (numbers only): `TTS-WRITE`,
  `TTS-STOP`, `TTS-PLAY-HTTP`.
- **Fix (error reporting).** `tts_test_play_post` drains the remaining request body when decoding
  fails so the 400 JSON response reaches the client, and only reports `transfer_failed` when the
  HTTP body really was not fully received; a decode/WAV rejection reports `invalid_wav`.
- **Executed evidence (host + SERIAL-HIL/REAL-UPSTREAM device, firmware `fd021c1-dirty`).**
  Host `ctest` 9/9 PASS with the new general-rate cases (`product_protocol`). Device raw HTTP
  POST of the full 857,644-byte piper WAV: `200 {"ok":true,"bytes":857644,"samples":933441}`,
  log `TTS-PLAY: ms=19433 dma_ovf=0 result=0`. Real portal UI in headless Chrome (send text →
  "Voice HAT'ten oynat"): status "Ses yanıtı Voice HAT üzerinden oynatıldı.", `{"ok":true,
  "bytes":700972,"samples":762913}` and `ms=15883 dma_ovf=0 result=0`, repeated once with the same
  result.
- **Limits.** No audio was listened to and no acoustic measurement (volume, pitch, intelligibility,
  or the 22.05 kHz linear interpolation quality) was made. The 48 kHz/16 kHz/24 kHz paths are
  unchanged except for the block-alignment padding, which is exercised by every playback teardown.
  Real spoken STT/turn/TTS remains **NOT EXECUTED**; full product TTS still buffers a single
  provider answer (192 KiB).

## Increment 2026-12-18: heartbeat thinking prompt during the device STT/LLM wait

- **Request.** While the recorded speech is sent to STT (and the LLM/TTS chain runs), play the
  operator's `06_hmm_oneshot.wav` prompt on the Voice HAT speaker with a fade-in, end it with a
  fade-out as soon as the TTS answer can be played, then play the TTS answer. A first version
  looped the prompt seamlessly back-to-back; the operator reported the continuous repetition was
  uncomfortable and asked for a heartbeat-like periodic beat with silence between repetitions.
- **Implementation.** `thinking_loop_data.c` holds the prompt as 8 kHz mono S16 PCM in flash
  (3,599 frames, 7,198 bytes, 0.45 s; 63-tap 3.4 kHz low-pass and linear resample applied once
  offline, natural decay kept, no seam crossfade). `thinking_loop.c` renders one 10 ms block (80
  source frames repeated 6 times into 48 kHz stereo 32-bit slots, 3,840 bytes) of a heartbeat
  cycle: prompt frames with a 20 ms taper on both edges (`YKV_THINKING_EDGE_FRAMES`), then
  `YKV_THINKING_GAP_FRAMES` = 4,800 frames (0.60 s) of digital silence, cycle 8,399 frames
  (~1.05 s), wrapping block-aligned. `audio_thinking.c` runs a 3,072-byte-stack task at priority 18
  that owns the playback session end to end (`audio_playback_start` -> per-block
  `audio_playback_write` -> `audio_playback_finish`), applying a 0.5 s fade-in from silence
  (`YKV_THINKING_FADE_IN_FRAMES`) and a 0.25 s fade-out on stop (`YKV_THINKING_FADE_OUT_FRAMES`,
  25 blocks). Only the context block, 32 level peaks and a few flags sit in RAM.
- **Lifecycle.** `stt_record_worker` starts the prompt after it releases the I2S device and before
  the STT uploader is woken, so the prompt and the STT request run in parallel.
  `pipeline_tts_start` (2xx and valid WAV header) calls `ykv_thinking_stop()` and waits for the
  thinking task to finish before `audio_playback_start()` for TTS; `pipeline_fail` and the STT
  error/abort path also stop it. `ykv_thinking_start()` waits only for the session to be
  established (2 s bound) so a failing audio open is reported; `ykv_thinking_stop()` waits up to
  5 s for the fade-out and teardown.
- **Crash found and fixed (SERIAL-HIL).** The first implementation called
  `audio_playback_start()` in the capture worker and `audio_playback_finish()` in the thinking
  task. The session mutex was therefore released by a task that did not take it, disinheriting a
  stale/freed TCB and corrupting the heap: the device reset with
  `Guru Meditation Error: Core 0 panic'ed (LoadProhibited)` at `tlsf_free` from
  `esp_http_client_cleanup` (`tts_stream_piece`) or in `tcp_segs_free`/`tcp_slowtmr`. Moving the
  whole session into the thinking task fixed it; the prompt sound itself was never the cause
  (`THINK: ... stack=1332 result=0` before the crash).
- **Status surface.** `GET /api/stt-test/record/status` adds `thinking` (bool) and `think_level`
  (0..100, 0 during the gap) to the `transcribing` and `pipeline` responses; `portal.html` appends
  "(düşünme sesi çalıyor)" while it is active. No secret, header or prompt content is logged.
- **Executed evidence.** HOST-UNIT: host `ctest` 9/9 PASS; `test_thinking_loop_render` checks the
  gain ramp, edge taper, 80-frame x6 block layout, gap silence, cycle wrap and capacity failures,
  and asserts the stored prompt length and block-aligned gap/fade constants. Build: firmware
  builds (`yankivo.bin` 44% free) and flashes to COM7. SERIAL-HIL + REAL-UPSTREAM (real STT, real
  LLM, real piper TTS, firmware `23075e5-dirty`): `STT-REC` -> `THINK: start frames=3599
  cycle=8399 setup_ms=17` -> `PIPE: llm done status=200` -> `THINK: ms=11373 beats=10 stack=1332
  result=0` -> `TTS-PLAY: ms=484 dma_ovf=0 result=0` -> `PIPE: tts ... failed=0` -> `PIPE: done
  llm=200 tts=200`; repeated four times after the fix (e.g. `THINK: ms=13741 beats=12 stack=1340
  result=0`, TTS 190,030 samples) with no reset, free heap 154-159 KB, status JSON showing
  `thinking:true` and alternating `think_level` values during the prompt and 0 in the gaps.
- **Limits.** No acoustic verification is possible from the agent side: the heartbeat rhythm,
  gap comfort and the fade-in/out were not listened to (ACOUSTIC **NOT EXECUTED**); the operator's
  listening check is required. Gap (0.60 s) and edge taper (20 ms) are fixed compile-time
  constants; no panel control was requested.

## Increment 2026-12-18 (later): heartbeat.wav prompt at 40% volume

- **Request.** The operator replaced the prompt source with `heartbeat.wav`, reported the first
  heartbeat result as "slightly mechanical", and asked for the thinking sound to play at 75% of
  the normal (TTS) playback level, lowered in a follow-up to **40%**.
- **Prompt.** `thinking_loop_data.c` was regenerated from `heartbeat.wav` (44.1 kHz stereo S16,
  38,090 frames, 0.86 s): channel average to mono, same 63-tap 3.4 kHz low-pass and linear
  resample as before, no seam crossfade or loop-seam taper beyond the 20 ms beat-edge taper.
  Stored prompt: 6,909 frames = 13,818 bytes = 0.86 s in flash (was 3,599 / 7,198 / 0.45 s).
  Heartbeat cycle is now 6,909 + 4,800 = 11,709 frames (~1.46 s). The "slightly mechanical"
  character was not altered in code; the waveform itself was only converted/resampled and the
  edge taper/gap are unchanged.
- **Volume.** `YKV_THINKING_VOLUME_Q16 = (40U << 16) / 100U` (0.40 in Q16, rounded) is applied
  in `ykv_thinking_render_beat` after the fade-in and edge gains (`combined * 0.40 >> 16`). The
  TTS playback path is unchanged and has no software gain, so 40% is relative to the same digital
  full scale TTS uses. `test_thinking_loop_render` asserts `beat_level == 400` for a 1000 sample
  at unity gain, 200 at half fade gain, and the stored prompt length 6,909.
- **Executed evidence.** HOST-UNIT: host `ctest` 9/9 PASS. Build/flash: `yankivo.bin` %44 free,
  COM7 flash OK. SERIAL-HIL + REAL-UPSTREAM (firmware `6591a3a-dirty`, real STT/LLM/TTS):
  `STT-REC` -> `THINK: start frames=6909 cycle=11709 setup_ms=17` -> `PIPE: llm done status=200`
  -> `TTS-PLAY: ms=14972 dma_ovf=0 result=0` -> `THINK: ms=15051 beats=10 stack=1328 result=0`
  -> `TTS-PLAY: ms=1872 dma_ovf=0 result=0` -> `PIPE: done llm=200 tts=200`, no reset, free
  heap 154-159 KB. Earlier 75% firmware `e7fab0a-dirty` also ran clean; one run there logged
  `THINK: start` and then a device boot (`Audio capture arena unavailable; I2S playback remains
  available`, 69,440 bytes captured, 59 dropped), not reproduced and not attributed to the
  thinking code.
- **Limits.** ACOUSTIC **NOT EXECUTED**: the new prompt, the 40% level and the "mechanical"
  character were evaluated by the operator, not measured by the agent.

## Increment 2026-12-18 (later): system prompt in the LLM record

- **Request.** Keep the LLM panel's request-text box (`role: user`) unchanged; add a separate
  system-prompt box whose text is stored in the `llmtest` NVS record and sent with `role:
  system` on every LLM request. The STT-triggered pipeline keeps the STT transcript as the user
  content and uses the saved text as the system content.
- **Config.** System prompt is heap-owned (`char *system_prompt` +
  `size_t system_prompt_length`); there is no fixed character cap. Validation: empty/NULL allowed;
  otherwise strict UTF-8 without C0 controls other than TAB/LF/CR and no DEL. `apply_json` accepts
  `system_prompt` (string, optional; omitting retains, `""` clears, duplicates and non-strings
  rejected), and both `encode_json` (NVS) and `public_json` (GET) include it. Persistence
  is bounded only by the `llmtest` JSON/NVS budget `YKV_LLM_TEST_JSON_MAX` = 24 KiB in the
  shared `nvs`/`testcfg` partition (64 pages = 256 KiB; pre-update `appcfg` records are not
  migrated); `YKV_LLM_TEST_PUBLIC_JSON_MAX` = 24 KiB + 256 bytes; prompt/config request bodies
  are bounded by `YKV_LLM_TEST_REQUEST_BODY_MAX` = 24 KiB (HTTP/heap budget).
- **Request bodies.** `ykv_json_llm_request_size(model, system_prompt, transcript, extras,
  count)` and `ykv_json_write_llm_request(...)` size/build the exact cJSON body dynamically: a
  non-empty prompt becomes the first `messages` element
  (`{"role":"system","content":...}`), followed by the unchanged single
  `{"role":"user","content":transcript}`; NULL/empty sends no system message and the body
  is byte-identical to the earlier format. `ykv_llm_test_chat` passes `config->system_prompt`
  (used by the panel request and by the device STT-LLM-TTS pipeline); `ykv_direct_chat` gains a
  system-prompt parameter and `turn.c` loads it from the stored `llmtest` record before each
  turn.
- **Portal.** `portal.html` keeps `#llm-input` and adds `#llm-system` (`Sistem istemi (system
  rolü; boşsa gönderilmez)`, no `maxlength`); `loadLlmTest()` fills it from GET and `#llm-save`
  sends `system_prompt` in the POST body. Inline-only asset rule unchanged (`test_provisioning`
  checks the new ids).
- **Executed evidence (historical, before the uncapped increment).** HOST-UNIT: host `ctest`
  9/9 PASS; firmware built and flashed to COM7. SERIAL-HIL + REAL-UPSTREAM partial (firmware
  `b1a2179-dirty`, real LLM `openclaw/main` via the device): POST with system_prompt returned
  `{"saved":true}`, GET returned the text; `POST /api/llm-test/request` returned HTTP 200 and
  the answer began with the prompt's `[SYS]` marker; clearing returned `"system_prompt":""` in
  GET.
- **Limits.** The STT->LLM->TTS pipeline was not re-recorded with a non-empty system prompt;
  ACOUSTIC **NOT EXECUTED**.

## Increment 2026-12-18 (later): remove arbitrary character limits; schema 4

- **Request.** Remove every arbitrary character limit (`#llm-system`, `#llm-input`, TTS/answer/
  transcript/pipeline/status text) so limits derive only from device memory, HTTP, NVS and heap
  budgets.
- **Config/portal.** `app_config` removed `llm_max_chars`/`tts_max_chars` and
  `APP_CONFIG_TEXT_MAX`/`APP_CONFIG_TEXT_DEFAULT`; `APP_CONFIG_SCHEMA_VERSION` is 4 and the config
  store requires exact schema/version, so older/unknown schemas fail closed without migration or
  old-secret reuse. The fix for upgraded devices keeps that rule: an explicit authorized
  first-setup provisioning save detects an incompatible-schema `meta` record, erases the `appcfg`
  namespace without decoding or migrating it, and writes a fresh schema-4 generation 1; corrupt
  current-schema records still fail closed and are never silently overwritten. A failed fresh
  first save erases any partial pending write so a retry is not poisoned. Boot logs
  `Incompatible appcfg schema; provisioning will replace it` when load returns `bad_schema`.
  Portal removed `#lmax`/`#tmax` and all `maxlength` attributes on the three prompt textareas; the
  default `#llm-input` value remains real UTF-8 `Merhaba, kendini kısaca tanıt.`; only fixed-schema
  provisioning inputs keep `maxlength`. The LLM/TTS/STT test records persist in the dedicated
  `nvs_test` partition bounded only by the 24 KiB JSON budget; prompt/config bodies by the 24 KiB
  body budget.
- **Writers/readers.** `json_protocol` answer/TTS validation/output no longer takes or enforces
  `max_chars` (bounded only by output capacity); LLM/TTS/STT request sizing is exact and dynamic
  from the heap; TTS input is not rewritten on-device, only split into chunks of ~180 Unicode
  scalars on sentence/word boundaries with no piece-count cap (`TTS_CHUNK_MAX` removed). Portal
  STT transcript and pipeline answers are heap-owned text slots
  under the record lock; status/pipeline JSON is dynamically sized and escaped.
- **Executed evidence.** HOST-UNIT: host `ctest` 10/10 PASS with
  `-Wall -Wextra -Wpedantic -Werror` (`audio_dsp`, `portal_config`, `provisioning`,
  `product_protocol`, `llm_test_config`, `llm_client_bounds`, `llm_client_transport`,
  `config_store_esp_mock`, `llm_test_store_mock`), including the config-store mock
  cases for old-schema rejection, first-setup replacement to generation 1, failed-first-setup
  retry and corrupt schema-4 non-overwrite, the shared `nvs`/`testcfg` store test with an
  18,606-character system prompt round-trip, oversized-record rejection preserving the committed
  record, `erase_all()` failure handling, `appcfg` isolation, factory-reset clear ordering and
  post-erase reuse, and the exact-budget/18,606-character regressions in `test_llm_test_config`
  and `test_llm_client_transport`. The host build is an **unsanitized** MinGW GCC 16.2.0 build
  (`-DYKV_HOST_SANITIZERS=OFF`): MinGW configure reported
  `Performing Test YKV_SANITIZER_RUNTIME_WORKS - Failed`, so no ASan/UBSan result is claimed.
  A mocked-fetch headless-Chrome DOM check passed 52/52 assertions (HOST-UNIT/DOM only).
  Historical build/flash: `yankivo.bin` `0xfb6b0` bytes (1,029,808; 44% app slot free; dedupe
  firmware `014097b`) was flashed to COM7; current review firmware is described below.
  SERIAL-HIL boot after reset (earlier image `0xfb6e0`, device still holding schema-3 NVS records
  because the app-only flash did not erase NVS): `No committed schema-4 configuration; opening
  setup AP`, `Incompatible appcfg schema; provisioning will replace it`, `Setup AP ready at
  http://192.168.4.1`, `Free heap: 160944; largest: 110592; config generation: 0`,
  `Audio capture arena unavailable; I2S playback remains available`.
- **Service settings inside test panels, final dedupe review and provisioning to `corpse`
  (SERIAL-HIL + partial NETWORK-HIL).** The rejected `475418e` combined `#services`
  fieldset/legend `Hizmet ayarları (STT, LLM, TTS)` and the intermediate standalone
  `.service-settings` fieldsets are gone. STT fields (`surl`/`smodel`/`sauth`/`sconfigured`/
  `slang`/`stimeout`/`smax`) live permanently inside `#stt-test`, LLM fields (`lurl`/`lmodel`/
  `lauth`/`lconfigured`/`ltimeout`) inside `#llm-test`, and TTS fields (`turl`/`tmodel`/`tauth`/
  `tconfigured`/`voice`/`ttimeout`/`speed`) inside `#tts-test`; there is no duplicate field and
  no shared/combined container. Dedupe commit `014097b` removed the duplicate test-only
  `llm-url`/`llm-model`, `tts-url`/`tts-model`, `stt-url`/`stt-model` controls and
  `Temel URL (/v1 ile bitmeli)`; the final review removed `llm-timeout`, `tts-voice`,
  `tts-timeout`, `stt-language` and `stt-timeout`, leaving each panel with exactly one `Temel URL`
  label/control, one `Model` label/control, one timeout label/control (`ltimeout`/`ttimeout`/
  `stimeout`, numeric with no HTML min/max limits, default 30 s), one dedicated Authorization label/control
  (`lauth`/`tauth`/`sauth`) and one language (`slang`) or voice (`voice`) control where
  applicable. Panel loaders only fill retained URL/model/language/voice/timeout fields when
  empty or when a test record exists; clearing a test config restores the matching `appcfg`
  values when available, otherwise defaults (`30`, `tr`, empty), clears the dedicated auth input
  and reloads the deleted test record. The moved fields carry `form="settings"` so they still
  submit with `#save`; all three test panels start `hidden disabled` in raw markup;
  `setServices()` toggles them when `wifi_ready&&connected`, so a staged Wi-Fi-only
  `complete:false` record can be completed after STA verification. Panel saves update only
  `llmtest`/`ttstest`/`stttest`; main `#save` updates schema-4 `appcfg`. An authorized save
  connected the device to `corpse` and wrote schema-4 generation 1. A fresh boot log (captured at
  1,500,000 baud) shows `Audio capture arena unavailable; I2S playback remains available`,
  `Verified Wi-Fi configuration generation 1; STA-only boot`, `Free heap: 168384; largest:
  110592; config generation: 1`, `STA ready: 192.168.2.117; portal http://192.168.2.117`,
  `Portal mDNS: http://yankivo.local`. Over `bride` (host did not join `yankivo-setup`),
  current firmware `332c19f-dirty` `GET http://192.168.2.117/api/diagnostics` returned 200 with
  `firmware_version:"332c19f-dirty"`, `sta_connected:true`, `ap_active:false`,
  `ip:"192.168.2.117"`, `join_state:"connected"`, `last_error:""`, `generation:1`,
  `portal_asset_bytes:12962`, `free_heap:162548-162856` (RSSI -66 dBm); `GET /api/config` returned 200
  with `schema:4`, `wifi.ssid:"corpse"`, `password_configured:true`, `wifi_ready:true`,
  `complete:false`, no secret values, timeouts 30 and `missing` listing the ten STT/LLM/TTS
  endpoint/model/secret fields. Each test-config GET returned 200 schema 1 with empty
  endpoint/model, `language:"tr"`, `system_prompt:""`, `timeout_s:30`, `silence_ms:600`,
  `headers:[]`, `extras:[]`, `configured:false`. Current firmware `yankivo.bin` is `0xfb720`
  (1,029,920 bytes, sha256
  `bd60797757577efa67bf3c279b63c3e2c97c3fd86ff693cb0c0115a243be06c5`, 44% app slot free,
  project version `332c19f-dirty`). The device `/` gzip body is 12,962 bytes (sha256
  `29d37adf524057c0639ee7dc61523eec1bad313133b833acc0479bb5f1be32da`), decompresses
  byte-equal to `portal.html` (strict UTF-8, 49,988 bytes, sha256
  `969a210a8720213556556880f67f485748f5b6c65e4349a8820caf9ec693cf81`), and is served with
  `Content-Encoding: gzip`. Live COM7 POST/GET/update/DELETE checks for the three test configs
  all returned 200 (HTTP `http://192.168.2.10:2099/v1` saved; trailing slash returned 400
  `invalid_base_url`; update applied `auto2`/45 s; DELETE cleared to `configured:false`) with no
  reset/panic; `GET /api/diagnostics` showed `free_heap:162548-162856` and
  `portal_asset_bytes:12962`. Live-device headless-Chrome DOM check passed 31/31 checks: status
  `Wi‑Fi bağlı. Şimdi STT, LLM ve TTS ayarlarını tamamlayın.`, `#save` before the single bottom
  `#stt-test`, each service's fields inside its matching test panel and unique, exactly one URL/
  model/timeout/Authorization label and control per panel, one STT language, one TTS voice, the
  default 0.6 s silence status text, no old duplicate labels/controls, no `id="services"`/
  `.service-settings` and no combined `Hizmet ayarları (STT, LLM, TTS)` heading, one `#stt-test`,
  zero `maxlength`.
- **Long system prompt storage and save fix (2026-12-19).** An 18,606-character `system_prompt`
  save failed with HTTP 413 `body: too_large` because the shared 24 KiB `nvs` partition left a
  12 KiB one-record JSON budget. Test records (`llmtest`/`ttstest`/`stttest`) now live in the
  shared 128 KiB `nvs` partition (`testcfg` namespace) (`0x1C0000`/`0x40000`, 256 KiB = 64 NVS pages), namespace
  `testcfg`, with `factory` `0x10000`/`0x190000`, `model` `0x1A0000`/`0x20000`, `nvs_test`
  `0x1C0000`/`0x40000`; this layout requires a full-layout flash. `YKV_LLM_TEST_JSON_MAX`,
  `YKV_LLM_TEST_REQUEST_BODY_MAX` and the panel config POST ceiling are 24 KiB;
  `YKV_LLM_TEST_PUBLIC_JSON_MAX` is 24 KiB + 256 bytes and GET allocates the response dynamically.
  Pre-update `appcfg` test records are explicitly not migrated; BOOT factory reset calls
  `ykv_llm_test_store_erase_all()` (`nvs_erase_all` on `testcfg`) in addition to
  `ykv_config_store_clear(NULL)`. Host `ctest` 10/10 PASS including `llm_test_store_mock` and the
  exact-budget/18,606-character regressions. Board rebuild succeeded (`yankivo.bin` `0xfb810` =
  1,030,160 bytes, sha256
  `04ea1b3c76da7fb5f2490faa530e380a8a55b1a95228555f304872d8e29a51b4`, 37% free in the
  `0x190000` app slot; partition table shows `factory` `0x10000`/1600K, `model`
  `0x1a0000`/128K, `nvs_test` `0x1c0000`/256K) and a full-layout flash over COM7 (bootloader,
  partition table, app and `srmodels.bin`) booted the new layout. Live COM7 evidence with the
  rebuilt image (`27fb278-dirty`): `GET /api/diagnostics` returned `sta_connected:true`,
  `ap_active:false`, `ip:"192.168.2.117"`, `generation:1`, `portal_asset_bytes:12962`,
  `free_heap:144264-163104`; `/` served gzip 12,962 bytes (sha256
  `29d37adf524057c0639ee7dc61523eec1bad313133b833acc0479bb5f1be32da`) decompressing to
  49,988 bytes (sha256
  `969a210a8720213556556880f67f485748f5b6c65e4349a8820caf9ec693cf81`, zero `required`,
  `#settings novalidate`, no `id="insecure"`/`allow_insecure_http`); LLM/TTS/STT config
  saves/GET/update/delete returned 200 (trailing-slash `/v1/` rejected 400 `invalid_base_url`);
  an 18,606-character `system_prompt` (sha256
  `03f2f7877d18d65daffe43e399146384603c71596fbf1bd5d3c8022e6b16eb0e`) POST returned
  200 `{"saved":true}`, GET returned 200 with `chars=18606 equal=True`, and DELETE cleared to
  `configured:false` with no reset/panic. The first `/` GET in the harness timed out while the
  serial reader was attached; a direct gzip `GET /` with `Connection: close` returned 200 and the
  hashes above, and repeated `/api/diagnostics` checks showed no reset/panic.
- **Long-prompt heap-budget refactor and live panel verification (2026-12-20).** The remaining
  `400 {"error":"memory"}` save failure was a heap-peak problem on the board's ~110,592-byte
  largest free block, not an NVS-budget failure: around a 17.1–17.5 KiB prompt the save path
  simultaneously held two config structs, the POST body, the prior prompt, the parsed cJSON
  tree/prompt copy and a growing cJSON print buffer. The fix eliminates redundant JSON trees and
  prompt copies instead of capping the prompt: length-bounded in-place JSON parsing with only JSON
  whitespace after the value (trailing garbage, embedded NUL and duplicate top-level fields
  including `schema` rejected), scratch configs without the prompt, prompt ownership transfer out
  of cJSON, allocation-free public/stored config and LLM/TTS request writers, direct parse of NVS
  records into the caller's config, NUL-terminated request bodies and early release of the prior
  config. Persistence remains bounded only by the 24 KiB JSON/NVS record budget and 24 KiB
  POST/request body budget. Host evidence: GNU ld `--wrap=malloc/calloc/realloc/free` accounting
  enforces the 110,592-byte live-byte ceiling in `test_llm_test_config` and `test_llm_test_store`
  for the 18,606-character apply/public JSON/stored JSON/LLM+TTS request writers/prompt parsing and
  NVS save/load, Authorization retention, TTS speed formatting, malformed/escaped/duplicate/NUL
  inputs and corrupted-record rejection; fresh host `ctest` is 10/10 PASS (HOST-UNIT, unsanitized
  MinGW GCC 16.2.0, `-DYKV_HOST_SANITIZERS=OFF`). Final firmware `yankivo.bin` is `0xf67f0`
  (1,009,648 bytes, sha256
  `90044bf85a4f257f231f9917d8d62f804ecbc32da9dc3ed1098a77b519eda6b0`, 38% app-slot free), built
  and full-layout flashed over COM7 (bootloader, partition table, app, `srmodels.bin`). Live COM7
  evidence (`82e1703-dirty`): an 18,606-character UTF-8 prompt containing Turkish text, quotes,
  backslash, newline and tab saved with `200 {"saved":true}`; `GET /api/llm-test/config` returned
  200 with `prompt_chars=18606`, byte-equal UTF-8 content, `timeout_s:120`, `configured:true`,
  `headers:["Authorization"]` and `extras:[user=string]`; `POST /api/llm-test/request` with
  `{"input":"ping"}` returned `200 {"ok":true,"status":200,"response":"Pong."}` (4.22 s);
  `{"input":"a\0b"}` returned `400 {"error":"invalid_input","field":"input"}`; the `P*18606`
  prompt was restored and requested 200 again; diagnostics showed `generation:1`,
  `sta_connected:true`, `ap_active:false`, `ip:"192.168.2.117"`, `portal_asset_bytes:12962`,
  `free_heap:154332-163100` and no reset/panic. The earlier request `401`/`502` was experimentally
  isolated to an invalid/unusable stored upstream token; no request-path code fix was needed and
  the live request succeeds with the valid stored Authorization. Limits: bounded save/GET/request
  evidence only; no full pipeline/acoustic re-record; device heap headroom/soak remains unmeasured.
- **Review boundaries/findings.** The implemented schema-4 `appcfg` contract uses per-service
  `authorization_header` full-line strings and `headers_configured` booleans rather than the
  canonical §4.5 input-only `headers_json` object; the historical test-record API still accepts
  `Authorization` as a header name for direct API callers (the portal UI restricts it to the
  dedicated field; duplicates are rejected case-insensitively and an empty value retains the
  stored value) and its GET returns header names/extras/voice/language/system prompt/timeout/
  silence plus `configured` rather than `headers_configured` only. Panel save buttons do not
  update `appcfg` (the portal footer states this); timeout inputs are numeric without HTML
  min/max limits and the portal displays/saves any positive integer seconds value in the stored
  16-bit field (1-65535 s, default 30 s).
  The canonical HTTPS-only baseline wording conflicts with the 2026-12-19 supplement operator
  correction: implemented `ykv_config_valid_base_url()` accepts HTTP and HTTPS unconditionally
  and ignores the legacy `wifi.allow_insecure_http` NVS compatibility field; the portal no
  longer edits or displays that field. The portal is optional-field only on the browser side
  (`#settings` `novalidate`, no `required`, no `reportValidity()`); backend completeness and
  named required-field validation (including `base_url`/`model_id`/`voice_id`/Authorization) are
  intentionally unchanged. The test-record scratch/load configs are heap-owned to avoid the
  observed post-save `SW_CPU_RESET` stack overflow on the 12 KiB HTTP task stack.
- **Limits.** NETWORK-HIL remains **PARTIAL**: Android/iOS/Windows captive prompts, full-service
  save to `complete:true`, reboot persistence of services, mDNS collision and BOOT30 factory
  reset are **NOT MEASURED**; `appcfg` is staged Wi-Fi-only (`complete:false`, service endpoints
  empty) and no test-prompt pipeline was re-recorded on this image. ACOUSTIC remains
  **NOT EXECUTED**. The host's only Wi-Fi adapter stays on `bride`; it is never associated with
  `yankivo-setup`. Bounded live COM7 HTTP checks on the `332c19f-dirty` image (`0xfb720`) saved,
  read, updated and cleared LLM/TTS/STT test records including HTTP `http://192.168.2.10:2099/v1`,
  rejected trailing slash `/v1/` with `invalid_base_url`, confirmed zero portal `required`
  attributes / `novalidate` / no `id="insecure"` or `allow_insecure_http`, and showed no
  reset/panic after the heap-owned scratch/load fix; this is bounded API/asset evidence, not H2a
  or H4 closure. The browser-side mandatory removal does not relax backend completeness/required
  schema validation, and canonical HTTPS-only text remains the baseline authority where it
  conflicts with the supplement's operator correction.
- **Device STT -> LLM -> TTS -> Voice HAT chain with HTTPS providers and long prompt (2026-12-20).**
  The saved 18,606-character `system_prompt` (`sha256` prefix `52bdc7d2d4c8b7b3`) was exercised
  unchanged on two consecutive live device chains using real HTTPS LLM (`model:"auto"`) and TTS
  (`model:"openbmb/VoxCPM2"`) tunnel endpoints plus local HTTP STT
  (`http://192.168.2.10:2100/v1`, `Systran/faster-whisper-small`, `tr`). Both runs moved through
  `capturing -> transcribing -> pipeline(llm 200) -> pipeline(tts 200) -> done` with serial
  evidence `PIPE: done llm=200 tts=200`: run 1 `bytes=261164 samples=130560` (capture
  `ms=2770 captured=88640 speech=1`), run 2 `bytes=629804 samples=314880` (capture
  `ms=2690 captured=86080 speech=1`); run 2 TTS reported `dma_ovf=1 result=0`, run 1
  `dma_ovf=0 result=0`. Sanitized heap telemetry was recorded at `stage-begin`,
  `config-loaded`, `llm-done`, `tts-config-loaded`, `tts-done`, `STT-REC: heap before-upload`/
  `after-upload` and `transcript chars`; diagnostics remained `sta_connected:true`, `generation:1`,
  `free_heap` ~150.5-150.7 KiB, with no `memory`, reset or panic. The record/upload path was also
  hardened: `s_record_worker_busy` prevents an overlapping start while the upload worker still
  lives after a capture error, active status readers block a new start until their streamed
  transcript/answer pointers are released, the 8 KiB `YKV_STT_RESPONSE_MAX` cap is shared, the
  shrunk transcript is wiped by its live allocation, and the capture path reuses the audio
  session RX block; three subsequent silent/no-speech attempts returned `409 busy` for overlaps
  and ended cleanly with `no_speech`, no panic/reset and recovered heap. Host `ctest` 10/10 PASS
  (unsanitized MinGW GCC 16.2.0, `-DYKV_HOST_SANITIZERS=OFF`); firmware `yankivo.bin` `0xf7630`
  (1,013,296 bytes, sha256
  `B7889ACB191BB90D5BA5ABA32D826C6FB9B6F1369114C49F2628C66DE76749DC`, 38% app-slot free) was
  rebuilt and full-layout flashed over COM7. Limits: host speaker stimulus (1 kHz WAV via `winmm`)
  only; no acoustic/listening or intelligibility result (ACOUSTIC **NOT EXECUTED**), STT was
  plain HTTP, and no soak/heap-fragmentation measurement was performed.

## Increment 2026-12-27: wake memory fix, lossless STT corpus test, uninterrupted answer playback

Working tree on top of `a475bc0`; final image `yankivo.bin` 979360 B, SHA-256
`8DBC99C491A5B4E3A8388920AB6CCB12A2AD766A2BF975BDDAE26CD56899DFE2` (ESP-IDF v5.4.1 `-Werror`
fresh build; host `ctest` 11/11 PASS; `design_audio_dsp.py --check` PASS; full-layout flashed
over COM7). Software/device evidence only; see
[capture DSP measurements](capture-dsp-measurements.md) section "2026-12-27 stability increment".

- **Wake-word `"memory"` error fixed:** the wake chime is played before the heap-aware STT ring
  sizing; the ring picks the largest candidate from `{131072, 98304, 81920, 65536, 49152, 40960}`
  fitting both free heap (49,152 B reserve) and largest free block (`STT_RECORD_NET_STACK + 4096 +
  2048`), with smaller-step retries and alloc-failure logs; the 192 KiB legacy capture arena is
  allocated lazily. Historical physical wake check (`wake-test-1798358881314850400`, WakeNet9s): WakeNet `Hi, Jason`
  detected, `WAKE-TONE: blocks=12 ms=181 result=0`, `STT-REC: ring bytes=65536 free=43972`,
  upload HTTP 200 for the 6000 ms silence window, silent local close, WakeNet re-arm, no `memory`
  error. Detection from the fixed laptop speaker is acoustically marginal (phrase/voice sensitive).
- **Production capture** no longer logs a `CAP-DSP` line per 10 ms block; `CAP-SES max_us` remains.
  The shared 36-tap Q15 FIR + 3:1 single-slot converter, scale and slot contracts are unchanged.
- **Answer playback** runs on a pinned core-1 decode/playback task (priority 19; `product_rx`
  pinned to core 0) with a heap-aware 16-98 KiB raw ring primed to ~85% (`capacity - capacity/7`)
  before the first sample and a prompt EOF exit (0/5 ms receive slices). Telemetry:
  `PIPE: tts-ring`, `PIPE: play-feed`, `TTS-PLAY: ms= dma_ovf= dma_active= result=`.
- **Real human-recorded speech corpus:** ten clean LibriSpeech validation clips
  (`clips/human-01..10.wav`, reference text in `clips/manifest.json`, speaker 1272, 3.1-5.1 s
  active spans) replace the PC-TTS clips in `ten_turn_human_test.py`; the playback gate requires
  `dma_active==0`, HTTP 200 for LLM/TTS and `play_ms` within `expected_play_ms -150..+350`.
  Two v16 runs (`human-ten-turn-1798358056837287900`, `human-ten-turn-1798358202877093500`):
  20/20 turns lossless (`captured == uploaded`, `dropped=0`, `CAP-SES ovf=0`), 20/20 automatic
  handoffs, all answer playback `dma_ovf=0 dma_active=0` with `play_ms - expected_play_ms` between
  -16.8 and -7.5 ms (rings 32-64 KiB, `feed_wait_ms=0`), both final silent windows 6000 ms with
  no STT request. Limitation: the device STT is configured Turkish (`language:"tr"`), so English
  transcript text is garbled (capture/playback gates unaffected); the answers in these runs were
  short (one TTS piece), so a multi-piece long-answer provider stall was not re-run.
- **Wi-Fi/TCP:** `CONFIG_LWIP_TCP_MSS=1200` and `CONFIG_LWIP_TCP_RTO_TIME=500` added to the
  committed 16 KiB window/mailbox settings in `firmware/sdkconfig.defaults`.


## Increment 2026-12-27 (later): long-answer TTS streaming and uninterrupted playback

Working tree on `0b8191b`; final image `yankivo.bin` 979456 B, SHA-256
`B62ACD42486549EF44AFEAA58B54B13405F14D2F63F84C70C477578D60FDFEC6` (ESP-IDF v5.4.1
`-Werror` fresh build, host `ctest` 11/11 PASS, flashed over COM7). Software/device evidence only;
see [capture DSP measurements](capture-dsp-measurements.md) section "2026-12-27 long-answer
playback increment".

- **Diagnosis:** the exact 559-character Turkish weather answer was split into four provider
  requests (~180-scalar sentence pieces). Each boundary paid the provider's 0.5-2.4 s
  time-to-first-byte; one direct v16 run showed `TTS-PLAY ms=40053` vs 38812 ms expected
  (`dma_ovf=125`, `feed_wait_ms=1154`), and proxy runs showed 112-869 ms feed/prime stalls. The
  same provider streams the full 559-character answer (38.9 s audio) in 3.8-4.9 s and a
  3927-character input (272 s audio) in 28.9 s.
- **TTS streaming fix:** the answer is now sent complete, unchanged, in ONE streaming HTTP
  request and forwarded wire-by-wire while the provider sends it; the ~180-scalar sentence
  splitter was removed. The pre-stream retry/error contract is unchanged.
- **Answer ring fix:** the pipeline raw-WAV ring is built from 4-24 independent 4 KiB blocks
  (16-96 KiB, 24 KiB heap reserve) rather than one contiguous stream buffer, so post-TLS heap
  fragmentation cannot shrink it to 32 KiB (~0.7 s); rings measured 57-74 KiB in v18.
- **v18 physical long-answer runs** (Turkish Piper prompt through laptop speaker, real device
  STT, mock LLM returning the exact 559-char answer, real Piper TTS, device speaker, COM7 +
  room microphone): three runs (`run-direct-1798362529066653600`,
  `run-direct-1798362584179690700`, `run-proxy-1798362638094064700`) all `PIPE: done llm=200
  tts=200`, `TTS-PLAY` within -14.9..-7.8 ms of `samples/48`, `dma_ovf=0`, `dma_active=0`,
  `feed_wait_ms=0-20`, rings 57344-73728 B, silent follow-up close. Room-microphone RMS gaps
  80-250 ms match natural Piper pauses, with no cluster at former piece boundaries or the last
  sentence. Limits: mock LLM (not OpenClaw) supplied the answer text; the computer microphone
  cannot judge speech intelligibility or audible-vs-spoken gap; no calibrated acoustic
  acceptance is claimed.

## Increment 2026-12-28: Wi-Fi-only save on a staged schema-4 appcfg

Working tree on `7befbd8`; final image `yankivo.bin` 979712 B, SHA-256
`CB3B4A4870F1919C8F108CEF5C9FA70E153CB9AE333873BCA6F5AAB55EE68140` (ESP-IDF v5.4.1
`-Werror` fresh build, host `ctest` 11/11 PASS, flashed over COM7). Software/device evidence only.

- **Reported bug:** changing Wi-Fi to SSID `unknown` / an invalid test password (typed or selected
  from `/api/wifi/scan`) failed with `Kaydedilmedi; önceki ayarlar korunuyor: config: incomplete`.
  Device state was a staged first-setup `appcfg` (`wifi_ready:true`, `complete:false`, empty
  services) while test records `llmtest`/`ttstest`/`stttest` held the provider values. The portal
  enabled service panels on `wifi_ready&&connected` and posted the full form to `POST /api/config`,
  which correctly requires complete schema-4 service groups and returned `incomplete`/`config`.
- **Fix (portal only):** `servicesReadyForAppcfg()` requires non-empty appcfg STT/LLM/TTS URLs,
  model IDs, voice and Authorization (typed line or `headers_configured`); `fullSave` is true only
  for `fullMode && (appcfg.complete || servicesReadyForAppcfg())`. Otherwise the main `#save`
  posts only `{wifi}` to `POST /api/wifi`. Staged saves report `Wi‑Fi kaydedildi` and ask for
  service completion; full saves still clear Authorization inputs. Backend schema-4 semantics are
  unchanged: `/api/wifi` merges strictly Wi-Fi over current config (staged or complete, empty
  password retains, `null` clears), `/api/config` still requires completeness, and
  `ykv_app_config_complete()` still gates turns.
- **Host coverage:** `test_wifi_update_preserves_stage_and_complete` verifies staged
  `unknown` / redacted test password save keeps `complete=false` and default service fields, while a complete
  appcfg save keeps services/secrets and `complete=true`; `test_provisioning` asserts the new
  portal routing and absence of the old `fullMode`-only fetch. Host `ctest` 11/11 PASS
  (`-Wall -Wextra -Wpedantic -Werror`, unsanitized MinGW GCC 16.2.0); `design_audio_dsp.py
  --check` PASS.
- **Physical/browser evidence:** COM7 flash and boot on v19 (`portal_asset_bytes:14281`, embedded
  portal SHA-256 `bcc9e87f773ad8555764741c2bf918d4edff7b68dcd7003cb65736c164266666` matching
  source). Headless Chrome CDP against the live portal confirmed staged manual entry and
  scan-list selection both POST only `{wifi}` to `/api/wifi` with `unknown` / redacted test password in the
  captured request and show `Wi‑Fi kaydedildi, nesil 5`; complete service input posts
  `{wifi,stt,llm,tts}` to `/api/config`; a complete appcfg keeps `/api/config`. Physical
  `POST /api/wifi` returned `200 {"saved":true,"generation":5,"wifi_ready":true,"complete":false}`;
  boot logged `Unverified Wi-Fi configuration; APSTA validation starts`, `Setup AP ready`,
  `config generation: 5`, then `STA down reason=201 (ap_not_found, join); retry scheduled, AP kept
  open`. After that failed join the device stayed on the setup AP; it was returned to `corpse`
  through the Wi-Fi-only path and the device is `generation:6`, `sta_connected:true`,
  `ap_active:false`, `last_error:""`, `ssid:"corpse"`, `complete:false`;
  `llmtest`/`ttstest`/`stttest` records remained intact.
  After the failed `unknown` join, the operator connected to `yankivo-setup`, saved the original
  `corpse` credentials through the fixed portal Wi-Fi-only path and confirmed the device joined
  `corpse`.
- **Limits:** `unknown` join success was not observed during the automated run (network absent
  from device scan at that time); full-service appcfg completion was browser-intercepted, not
  physically published. No password or token is recorded.

## Increment 2026-12-28: 4 MB OTA layout, single 128 KiB NVS and embedded WakeNet model

- **Layout:** `partitions.csv` replaces the 2 MB layout with a single `nvs`
  `0x9000`/`0x20000` (128 KiB, 32 pages), `otadata` `0x29000`/0x2000, `phy_init` `0x2B000`/0x1000,
  `ota_0` `0x30000`/0x1E0000 and `ota_1` `0x210000`/0x1E0000; `factory`, `model` and `nvs_test`
  are removed. `sdkconfig.defaults` selects 4 MB flash, enables `BOOTLOADER_APP_ROLLBACK_ENABLE`
  and preserves the committed lwIP values (`TCP_MSS=1200`, `TCP_RTO_TIME=500`, 16 KiB windows and
  mailboxes). Test records now use the default `nvs` partition's `testcfg` namespace
  (`llm_test_store.c`); `erase_all()` uses `nvs_erase_all` on that namespace only, so factory
  reset clears `appcfg` and `testcfg` without touching Wi-Fi NVS data.
- **Embedded model (historical WakeNet9s build):** `srmodels.bin` (125,947 B, `wn9s_hijason`) is generated by `movemodel.py` at
  build time and embedded in the application image; `wake_init()` calls `srmodel_load()` on the
  embedded bytes instead of `esp_srmodel_init("model")`. Linker map places it in flash/DROM
  (`0x3f41aaff`-`0x3f4396fa`) and `flash_args`/`flasher_args.json` contain no separate model write.
- **OTA:** `POST /api/ota` streams a raw `application/octet-stream` body in 4 KiB chunks through
  `esp_ota_begin(OTA_WITH_SEQUENTIAL_WRITES)`/`esp_ota_write()`/`esp_ota_end()`/
  `esp_ota_set_boot_partition()`, rejects 415/411/413/400, aborts the passive slot on failure, never
  buffers the image, and arms a deferred main-loop restart. `GET /api/ota/status` and
  `/api/diagnostics` expose slot/version/next slot/state/rollback; `main.c` confirms a
  `pending_verify` image only after portal, turn/WakeNet and audio startup succeed, otherwise rolls
  back. The WebUI has a bottom `#ota` fieldset outside `#settings` with status, file input, upload
  button, progress bar and Turkish errors (`XMLHttpRequest` upload progress).
- **Host/build evidence:** host `ctest` 12/12 PASS (new `ota_support`; updated NVS mock/store and
  provisioning/HTML assertions), `design_audio_dsp.py --check` PASS, ESP-IDF v5.4.1 `-Werror`
  MinSizeRel+LTO build produced `yankivo.bin` 1,113,296 B (SHA-256
  `E30824A979D2449CB908908B817D614FBB286B03C927F00D262B94F7BEF8647C`), 43% free in the 1,966,080 B
  slot. Software/build evidence only.
- **Migration and physical evidence (COM7):** pre-migration `GET /api/backup` was saved outside the
  repository (`21,211` B, SHA-256 `0deca0cc0bfdc96deb0e64be8610d498699ec2d22eded74080a67e98de630758`;
  plaintext secrets, never committed) and validated (`appcfg` Wi-Fi stage, `llmtest` 18,277-char
  system prompt, `ttstest`, `stttest`). After `erase_flash` and full 4 MB layout flash, first boot
  opened the setup AP with empty NVS; the operator restored the backup and the device joined
  `corpse` (generation 3, `complete:false`, Wi-Fi-only staged appcfg, all test records intact).
  Invalid OTA attempts returned 415 (`invalid_content_type`), 411 (`empty_body`), 413
  (`too_large`), 400 (`invalid_image` after writing non-image bytes, passive slot aborted) and an
  early connection close left `ota_0`/config untouched. Valid uploads switched
  `ota_0 -> ota_1 -> ota_0 -> ota_1` with `state:"valid"`, `pending_verify:false`, generation 3
  and identical `llmtest`/`ttstest`/`stttest` records after every restart. COM7 boot logs after OTA
  (historical WakeNet9s detail) show `WakeNet Hi, Jason model validated in embedded srmodels (direct WakeNet, no AFE);
  bytes=125947`, `OTA image confirmed valid; slot=ota_1 result=0`, and `WakeNet Hi, Jason direct
  model ready; runtime chunk=512 samples mono rate=16000; heap free=123224 largest=110592`.
  Limits: OTA is unauthenticated trusted-LAN HTTP; signed firmware/secure boot and portal auth are
  out of scope; a deliberately failing startup rollback test and a post-OTA physical audio/provider
  turn were not executed. No secret values are recorded.

## Increment 2026-12-30: OpenAI TTS `stream:true` raw PCM and direct streaming playback

- **Request:** TTS calls now send the complete input in one OpenAI-compatible streaming request:
  `response_format:pcm`, `stream:true`, `sample_rate:24000`, `speed` (plus saved extras and
  custom headers), and `Accept: audio/pcm, audio/wav`. The explicit `sample_rate` makes an
  OpenAI-compatible Speaches server resample native Piper rates (for example 22.05 kHz) to the
  24 kHz declared by the synthetic streaming header. `sample_rate` is reserved like `stream`,
  `response_format` and `speed` so extras cannot duplicate it.
- **Stream handling:** `ykv_tts_test_stream()` and the legacy `/api/turn` `ykv_direct_speak()`
  share `tts_stream_request()`. A 2xx non-RIFF body is treated as raw PCM16 LE mono 24 kHz
  (`audio/pcm`, chunked; ~0.1-0.4 s first bytes from the tested tiny-voca provider and
  ~0.8-1.0 s for short text through the configured Speaches endpoint), wrapped in one synthetic
  unknown-length WAV header (RIFF/data sizes 0xFFFFFFFF) and forwarded
  immediately through `start/write` callbacks. A provider that ignores `stream:true` and returns
  a RIFF/WAVE body is still parsed; a RIFF prefix that fails WAV parsing is rejected as
  `invalid_response` and is never reinterpreted as PCM. Failures before audio start remain JSON;
  mid-stream failures keep already-forwarded PCM.
- **Playback latency:** the device pipeline/manual streaming player primes an 8 KiB (~170 ms at
  24 kHz mono) initial ring cushion instead of 85% of the ring, so sound starts as soon as the
  stream produces its first sentence while the ring continues filling as a stall cushion.
- **Larger PSRAM rings:** the device pipeline ring prefers independent 16 KiB blocks in PSRAM, up
  to 128 blocks = **2 MiB** (~43 s of 24 kHz mono PCM16), keeping a 256 KiB PSRAM reserve; without
  PSRAM it falls back to the previous internal-RAM 4 KiB blocks (4-24 blocks, 16-96 KiB).
  `POST /api/tts-test/play` likewise selects a PSRAM `xStreamBufferCreateStatic` ring up to 2 MiB
  (candidates 2 MiB, 1 MiB, 512 KiB, 256 KiB, 128 KiB, 96 KiB ... 32 KiB) and primes only an
  8 KiB initial cushion (`TTS_PLAY_PRIME_BYTES`). Device evidence after app-only flash
  (`yankivo.bin` 1,372,736 B SHA-256
  `2B9D6ED2DD441A87A69A97D38A55D5282512307C1F2F0F8E9185120276D07FE4`):
  `PIPE: tts-ring bytes=2097152 psram=1 free=6443251 largest=6160384`,
  `PIPE: play-feed ring=2097152 prime_ms=510 ...`, `TTS-PLAY-ALLOC: ring=2097152 psram=1 ...`,
  and a half-second tone upload played with `TTS-PLAY: ms=483 dma_ovf=0 dma_active=0 result=0`.
  This is log/HTTP evidence; long-duration uninterrupted acoustic playback remains operator
  verification.
- **WebUI:** `POST /api/tts-test/request` still returns a chunked streaming WAV to the browser
  (one synthetic 24 kHz mono 16-bit header + PCM). The panel decodes and schedules each arriving
  PCM chunk immediately with Web Audio (no wait for the complete blob), retains the patched WAV
  blob for replay, and adds **Voice HAT'e akıştan oynat** (`POST /api/tts-test/play-request`,
  body with the `input` text) which streams the provider PCM through the device ring/real-time
  player directly to the Voice HAT and returns JSON after playback. The previous
  **Voice HAT'ten oynat** upload to `POST /api/tts-test/play` remains as replay.
- **Host/build evidence:** host `ctest` 12/12 PASS (GCC 16.2.0, unsanitized; includes new raw
  PCM, PCM mid-stream failure and invalid-RIFF TTS transport tests plus updated request JSON
  assertions). Fresh ESP-IDF v5.4.1 N16R8 build: `yankivo.bin` 1,372,496 B, SHA-256
  `2C4ED3EA6A25420E2FBDB0C0D6ECDE15E5393D7A56680C5177901D8CEE1CBC19`, 83% free in the 8,257,536 B
  OTA slot.
- **Live device evidence (192.168.2.117, COM9 app-only flash, NVS preserved):** diagnostics
  `portal_asset_bytes:16773`, new portal UI present; `POST /api/tts-test/request` for
  `Merhaba.` returned `200 audio/wav` chunked, first bytes ~0.80 s, 26,236 B total
  (synthetic header rate 24000, mono, 16-bit, RIFF/data 0xFFFFFFFF); `Kisa bir cumle.` first
  ~1.03 s, 49,084 B. `POST /api/tts-test/play-request` for `Merhaba.` returned
  `200 {"ok":true,"bytes":25120,"samples":25076}` in 0.91 s
  through the pipeline ring/player (TTS-PLAY diagnostics `dma_ovf=0` in prior tone check). This
  is command-level/HTTP and host evidence; physical speaker intelligibility and a full
  WakeNet->STT->LLM->TTS turn remain to be verified by the operator. No secret values are
  recorded.

## 2026-12-30 early SSE STT/LLM/TTS streaming

- **Implementation:** the device STT→LLM→TTS chain now uses SSE for all three stages: STT
  multipart `stream=true` with `transcript.text.delta`/`.done`/`[DONE]`; LLM `stream:true` with
  `choices[0].delta.content`/`[DONE]`; TTS `stream:true` + `stream_format:"sse"` with
  `speech.audio.delta` base64 PCM plus `speech.audio.done`. The first STT delta opens the chunked LLM
  request body, and the first LLM content delta opens the chunked TTS request body. Final JSON tails
  are sent before each response is read. The TTS response feeds the existing synthetic streaming
  WAV + 2 MiB PSRAM ring + `ykv_pipeplay` real-time path.
- **Host evidence:** the host build (`YKV_FROZEN_FIRMWARE_DIR=D:/yanviko/firmware/main`, GCC
  16.2.0, `-Wall -Wextra -Wpedantic -Werror`) passed all 12 test executables, including new
  SSE/STT-delta/LLM-delta/TTS-base64 split/early chunked request tests and existing follow-up
  source-order checks. This is software evidence only.
- **Build and live device evidence (192.168.2.117, N16R8, app-only flash at 0x30000, NVS preserved):**
  fresh clean N16R8 build (`build_n16r8.py`) `yankivo.bin` 1,379,088 B, SHA-256
  `50ECD720FC7723D3C2F76894F0131C10AA2A915B491F6FCCB078CEE99AE8ADC8`; `/api/diagnostics` reported
  `ota_slot:ota_0`, STA connected, free heap ~8.4 MB. One physical speaker-injected turn on the
  saved NVS STT/LLM/TTS records logged `STT-UP: bytes=156800`, `PIPE: early llm first delta`,
  `PIPE: early llm reused=1 mismatch=0 log=1`, `PIPE: early tts first delta tts=1`,
  `PIPE: llm done status=200 chars=30 early=1`, `PIPE: tts-ring bytes=2097152 psram=1`,
  `PIPE: tts bytes=116268 samples=116224 failed=0 error=none`,
  `PIPE: done llm=200 tts=200 bytes=116268 samples=116224`, followed by the automatic silent
  follow-up closing as `no_speech`; no reset/panic. A second speaker-injected turn reproduced the
  early path (`STT-UP: bytes=214400`, `PIPE: early llm first delta`,
  `PIPE: early llm reused=1 mismatch=0 log=1`, `PIPE: early tts first delta tts=1`,
  `PIPE: llm done status=200 chars=3 early=1`, `PIPE: tts-ring bytes=2097152 psram=1`,
  `PIPE: tts bytes=22572 samples=22528 failed=0 error=none`,
  `PIPE: done llm=200 tts=200 bytes=22572 samples=22528`) and then its silent follow-up
  `closed without speech`; the device later showed a Wi-Fi reconnect during an idle period but the
  turn itself completed without reset/panic. The turn used the configured `manas` STT,
  `openclaw/main` LLM and `oddadmix/tiny-voca-turkish` TTS (`tr_female`) records; no credentials
  are recorded. This is command/serial evidence, not full acoustic acceptance or long-soak H4/H5.

## 2026-12-30 ten-turn acoustic content acceptance run

- **Host-side protocol test (speaker->ESP32 HAT microphone->STT->LLM->TTS->HAT):** 10/10 turns
  completed and passed with the saved `manas` STT, `openclaw/main` LLM and
  `oddadmix/tiny-voca-turkish` (`tr_female`) TTS records (GET `/api/tts-test/config` confirmed
  `http://192.168.2.10:2102/v1`; header values are not recorded). Prompt WAVs were generated
  through the device `/api/tts-test/request` endpoint using those NVS TTS settings, then played
  acoustically from the laptop speaker (Senary Audio WASAPI, 48 kHz stereo, mono duplicated to
  both channels after confirming a 1-channel WASAPI stream produced garbled acoustic pickup).
  Turn 1 was API-started (`/api/stt-test/record/start`); turns 2..10 were automatic firmware
  follow-ups. Evidence run: `D:\yanviko-work\ykv-10turn-20261230\content-ten-turn-1798653425455494800`
  (`report.json`, `report.txt`, `serial.log`, `events.jsonl`).
  Results: every STT transcript matched the expected prompt after Turkish case/punctuation
  normalization (10/10 exact, 0 dropped capture blocks, lossless PCM upload), every LLM status
  UI answer was non-empty, matched expected-answer keywords (10/10), and had `PIPE: llm done`
  chars equal to the UTF-8 answer length; every turn logged `PIPE: early llm first delta`,
  `PIPE: early llm reused=1 mismatch=0 log=1`, `PIPE: early tts first delta tts=1`,
  `TTS-PLAY result=0`, `PIPE: tts bytes/samples failed=0 error=none`, and
  `PIPE: done llm=200 tts=200`; the final silent follow-up window closed locally at 6000 ms
  with no STT upload (`FOLLOWUP: closed without speech`). Answer audio samples ranged from
  30,720 to 279,040 samples (0.6 s to 5.8 s at 24 kHz mono) and all were played to completion.
- **Environmental notes:** the device Wi-Fi link was intermittently disrupted during the run
  (STA `disconnected`/`ap_not_found`/`auth_failed` reconnects, DHCP lease changed from
  `192.168.2.117` to `192.168.2.103`, mDNS `yankivo.local`); failed trials were discarded and
  the final passing run had no reset/panic. TX DMA idle-eviction counts (`dma_ovf`) rose on
  turns with provider/ring stalls while `dma_active=0` and `result=0`. This remains acoustic
  loopback/command evidence, not long-soak H4/H5 acceptance.

## 2026-12-30 WakeNet10 `wn10_alexa` model selection and S3 AES-DMA model-create fix

- **Source/configuration update:** `firmware/sdkconfig.defaults` selects
  `CONFIG_SR_WN_WN10_ALEXA=y`; `wake.c` validates model name `wn10_alexa`, the two packaged
  files (`wn10_data` 757,312 B and `_MODEL_INFO_` `wakenet10_tts4h12q16p1_alexa_3_0.6_0.609`)
  and runtime phrase `alexa`. `portal.html` and host provisioning test use “Alexa”.
  WakeNet10 packages `p1` for ESP32-S3 (757,312 B model data) and no `wn9_index` file.
  The wake task stack is 24 KiB for the deeper ESP-DL/flatbuffers WakeNet10 create path.
- **Root cause and fix (S3):** ESP-SR 2.6.2's WakeNet10 loader (`libdl_lib.a`) calls
  `esp_aes_crypt_ctr` directly. IDF v5.4.1 still compiles the S3 AES DMA backend even with
  `CONFIG_MBEDTLS_HARDWARE_AES=n`, and `esp_aes_wait_dma_done()` spins forever on this board
  (the same AES-DMA lockup previously avoided for WPA EAPOL). `firmware/main/esp_aes_soft_compat.c`
  adds `__wrap_esp_aes_crypt_ctr` using the mbedTLS software AES-CTR path; the S3 build links
  `-Wl,--wrap=esp_aes_crypt_ctr` plus `--undefined=__wrap_esp_aes_crypt_ctr`
  (`firmware/CMakeLists.txt`, `firmware/main/CMakeLists.txt`). Only the CTR operation is
  redirected; init/setkey/free remain the IDF hardware-free context helpers.
- **Build and boot evidence:** host tests PASS (12/12, GCC `-Wall -Wextra -Wpedantic -Werror`).
  Fresh N16R8 build produces `srmodels.bin` 757,473 B and app `yankivo.bin` 2,008,672 B
  (SHA-256 `5BC8F879E612145526B4A0A5BE0FA618307A7CF12EA9B433754BE4A8C2E9EDB2`; the
  AES-wrap development image was `6595282C67CD65D646F8B71D2C68EFAF65C38B80D82408C8E4C7C9D42E584CD0`);
  COM9 app-only flash (`0x30000`, NVS preserved) boots and logs
  `WakeNet Alexa model validated in embedded srmodels (direct WakeNet, no AFE); bytes=757473`,
  `WakeNet model create heap after: free=7795151 largest=7602176 model=ok`, and
  `WakeNet Alexa direct model ready; runtime chunk=512 samples mono rate=16000`.
- **Live acoustic evidence (2026-12-30, device STA `192.168.2.103`, COM9, saved NVS
  STT/LLM/TTS records; laptop speaker Senary Audio WASAPI 48 kHz stereo):** “Alexa” played from
  `alexa.wav` triggered `WakeNet Alexa detected`, `WAKE-TONE: blocks=12 ms=191 result=0`, and the
  wake flow. The subsequent question played after the tone captured 2790 ms (89,280 bytes,
  `peak=943 level_max=390 speech=1 dropped=0`), produced `STT-REC: transcript chars=30`,
  `PIPE: llm done status=200 chars=10 early=1`, `TTS-PLAY: ms=853 dma_ovf=14 dma_active=0
  result=0`, `PIPE: done llm=200 tts=200 bytes=34860 samples=34816`, then the silent
  follow-up closed with `FOLLOWUP: closed without speech` and WakeNet re-created its model.
  Evidence log: `D:\yanviko-work\ykv-wn10-20261230\wake-e2e-20261230.log`.
- **Scope note:** this is one live acoustic WakeNet10 end-to-end turn, not a new 10-turn or
  long-soak H4/H5 run; the earlier 10/10 acoustic acceptance remains dated WakeNet9s evidence
  (`06ae9ba`). No secret values are recorded.
- **Historical records:** WakeNet9s `wn9s_hijason` / “Hi, Jason” entries in earlier increments
  are retained as dated evidence and are not rewritten as WakeNet10 measurements.

## 2026-12-31 Onboard RGB status LED

- **Driver:** `firmware/main/status_led.c` drives the ESP32-S3-DevKitC-1 onboard
  WS2812-compatible addressable RGB LED through the IDF RMT TX peripheral at 10 MHz ticks
  (T0H 0.3 us, T0L 0.9 us, T1H 0.9 us, T1L 0.3 us, 50 us reset, GRB MSB-first). Both board
  revision pins are driven at the same time: GPIO38 (v1.1) and GPIO48 (first revision); the
  unused pin is a free header pin on the other revision. `status_led_pattern.c` is the pure,
  host-tested state/colour selector.
- **Patterns (documented in `firmware/README.md`):** error = latched solid red; heartbeat
  thinking prompt playing = rainbow pulse (2.4 s hue cycle, 0.8 s brightness pulse, 20 ms
  update); accepted wake = solid green held 5 s; ready with connected/time-synchronised Wi-Fi
  = solid blue; otherwise off. Priority: error > heartbeat > wake > ready.
- **Wiring:** wake detection calls `status_led_notify_wake_detected()` from `wake.c`;
  `audio_thinking` activity drives rainbow; Wi-Fi connect/disconnect clears/sets the error
  latch; STT/LLM/TTS pipeline failures, product turn failures and startup failures set error;
  successful turn completion clears the transient error latch.
- **Host evidence:** `test_status_led_pattern` added; host suite 13/13 PASS
  (`-Wall -Wextra -Wpedantic -Werror`, unsanitized MinGW). Fresh N16R8 build
  `yankivo.bin` 2,018,448 B, SHA-256
  `140FF3B03B5059E14EFD3BB99BB262EBDFF57A0187A8FC6C09BAAEA4BEE43557`
  (earlier LD development image `1A42514FAC4F5A182566F8C489F22E86A78ED6D88932C8BD5F14562E75CDB9AB`).
- **Live device evidence (COM9, 192.168.2.103, app-only flash 0x30000, NVS preserved):**
  boot logged `STATUS-LED: onboard RGB ready gpio=38,48 channels=2`; after STA ready and
  time sync, `STATUS-LED: mode=ready/blue r=0 g=0 b=255`; acoustic “Alexa” run logged
  transitions `mode=wake/green r=0 g=255 b=0`, `mode=heartbeat/rainbow ...`,
  and `mode=ready/blue r=0 g=0 b=255` after the answer playback, alongside the complete
  `WakeNet Alexa detected`/`PIPE: done` flow. Operator confirmed the onboard LED lit and
  appeared blue in the ready state, and after the live wake/heartbeat sequence reported it was
  exactly as wanted. This is software/serial evidence plus a direct operator observation, not
  calibrated optical emission or a state-by-state photograph.
- **Scope note:** boot/setup/connecting states are implemented and covered by host pattern
  tests/wiring review; red error was verified on the live device with the error-simulation run
  below.

## 2026-12-31 Onboard RGB error simulation (live)

- **Run:** the operator saved a deliberately invalid STT setting and tried the wake flow. After
  boot to `STATUS-LED: mode=ready/blue`, an acoustic “Alexa” wake logged
  `WakeNet Alexa detected` and `STATUS-LED: mode=wake/green r=0 g=255 b=0`; the subsequent STT
  upload failed (`STT-UP: bytes=0`, `STT-REC: upstream failed err=28674 status=0 pcm=0`), and the
  status LED switched to `STATUS-LED: mode=error/red r=255 g=0 b=0`. Status JSON reported
  `{"state":"error","ok":false,"error":"request_failed","status":0,"ms":140}`. The operator
  confirmed the error test (“error testi de başarılı oldu”). This verifies the red error pattern
  and its wiring end to end; the transient error latch clears on the next accepted wake or
  successful turn completion. Evidence log: `D:\yanviko-work\ykv-led-20261231\led-error-evidence.log`.
  The test left the NVS `stttest` record invalid; the operator must restore a valid STT setting
  (or a backup) for wake listening to be re-enabled.
- **Test image:** same final both-pin build as above (`yankivo.bin` 2,018,416 B, SHA-256
  `F301DC0300E4DB86F36ACBEFAE8DA36BD9E3365E37610016A4FBEC447A2654EF`), app-only flash
  (`0x30000`, NVS preserved). No secret values are recorded.

## 2026-12-31 Voice HAT TTS playback level parameter

- **Setting:** `ttstest` gains `playback_gain_percent` (integer percent, 50..400, default 100;
  `#ttsgain` in the TTS panel). It is validated with the shared test-record parser, returned by
  `/api/tts-test/config`, and carried by plaintext backup/restore. Existing records without the
  field default to 100. The request-side `speed` field and provider stream stay unchanged.
- **Gain stage:** `ykv_wav_stream_init_gain()` / `ykv_wav_stream_init_unknown_gain()` store a Q16
  gain and scale each emitted 48 kHz stereo frame after WAV decode/resample, saturating to the
  signed 16-bit range (values above 100 may clip loud peaks). The device pipeline
  (`pipeline_play_ctx_t`), TTS panel Voice HAT stream/replay endpoints, and legacy
  `ykv_direct_speak()` product turn all pass the saved percentage.
- **Host evidence:** `test_product_protocol` covers unity/double/half/150% gain and saturation on
  known-length and unknown-length streams plus invalid-range rejection; `test_llm_test_config`
  covers default, round-trip, GET visibility and rejection of invalid/duplicate gain values;
  `test_llm_client_transport` covers `ykv_direct_speak()` down to the emitted I2S frame bytes;
  `test_provisioning` checks the `#ttsgain` panel control and save/load script. Host suite 13/13
  PASS (`-Wall -Wextra -Wpedantic -Werror`, unsanitized MinGW).
- **Scope note:** this is host-unit/software evidence; live acoustic level verification depends on
  the device run and operator listening test.

## 2026-12-31 Two-microphone Voice HAT AFE front end (AEC, BSS/SE, VADNet, AGC, NSNet2)

- **Pipeline:** `audio_product_capture_afe_pcm()` feeds ESP-SR AFE `MMNR` at 16 kHz
  (`mic0=slot 0`, `mic1=slot 1`, `N=0`, `R=playback reference`). AFE config uses low-cost AEC
  (`AEC_MODE_SR_LOW_COST`) and low-cost AFE mode (`AFE_MODE_LOW_COST`), with SE/BSS, VADNet
  (`vadnet1_medium`) and WebRTC AGC still enabled. The vendor `afe_config_check()` clears
  `ns_init` when the two-mic SE path is active, so `nsnet2` runs as an explicit external NS
  stage on the AFE enhanced mono output before STT and external WakeNet10. The wake listener
  and STT recorder each own a per-session AFE + NSNet2 instance.
- **Decoupling and scheduling:** the capture loop only converts 10 ms I2S blocks and pushes
  MMNR frames into a 2 s PSRAM input ring; a dedicated `afe_work` task (PSRAM stack) feeds AFE
  and runs NSNet2. On N16R8 `afe_work` shares core 1 (priority 4) with the AFE internal task;
  it yields one tick per feed chunk so the 5 s task watchdog is not starved. I2S capture runs
  at priority 9 (STT on core 0, wake on core 0), the STT uploader at priority 7 so the 40 KiB
  STT ring is drained. On capture end I2S RX is disabled before AFE drain and an RX overflow is
  logged (`rx_overflow_delta`) instead of failing the capture as `audio_unavailable`.
  `AFE-CAP` reports `feed_max_us/feed_avg_us` and `ns_max_us/ns_avg_us` telemetry.
- **Playback reference:** `audio_ref_push_playback()` uses a lightweight 3:1 decimation of the
  TX S32 stream instead of the capture FIR, so the real-time playback pacer keeps its CPU
  budget and AEC still receives a 16 kHz reference.
- **Models:** `sdkconfig.defaults` adds `CONFIG_SR_NSN_NSNET2=y` and
  `CONFIG_SR_VADN_VADNET1_MEDIUM=y`; `srmodels.bin` packs `nsnet2`, `vadnet1_medium` and
  `wn10_alexa`; `wake_init()` validates all three names before listening.
- **Barge-in foundation:** the product policy remains half-duplex (no barge-in; wake/STT are
  gated by the existing busy/exclusive rules). A playback-reference ring is populated from the
  real I2S TX stream in `audio_product.c` and consumed as the AFE `R` channel; during
  capture-only sessions it resets to silence. Enabling barge-in later only needs policy/feed
  scheduling changes, not a new input format.
- **Device evidence (COM9, app-only flash, NVS preserved):** boot log confirms the AFE config
  (`aec=1/0 se=1 ns=0/none vad=1/vadnet1_medium agc=1/0 type=0 mode=0 pcm=4 mic=2 ref=1`),
  NSNet2 model ready (`chunk=512 rate=16000`), AFE session ready (`feed_chunk=1024
  fetch_chunk=512 channels=4`). A 6.0 s silent-room STT capture completed with
  `AFE-CAP: emitted=600 vad_speech=0 fed=96256 fetched=96256 feed_max_us=39334
  feed_avg_us=32067 ns_max_us=13705 ns_avg_us=12266 ns_calls=188 dropped_in=0`,
  `STT-REC: captured=192000 ... dropped=0`, and provider HTTP 200 (`pcm=192000`). The provider
  `192.168.2.10:2101` was reachable (HTTP 200 `/v1/models`). Earlier high-perf/high-priority
  builds measured `rx_overflow_delta=393` and `feed_max_us=46497 ns_max_us=12765`; the current
  build has `dropped_in=0` and zero RX overflow. A TTS play-request test (`102444` bytes)
  logged `TTS-PLAY: ms=2883 dma_ovf=76 dma_active=0 result=0`; `dma_active=0` shows no
  active-write TX underrun, while `dma_ovf` includes idle queue evictions.
- **Host evidence:** full host suite 13/13 PASS (`-Wall -Wextra -Wpedantic -Werror`). Firmware
  build adds ~0.93 MiB of PSRAM heap usage during AFE session creation; app image is
  `2,940,864` B (64% OTA-slot free). Wake/model validation and AFE metadata/log paths were
  exercised on device; acoustic microphone slot/far-field quality, live Alexa wake and the
  spoken "Naber" transcription with the new AFE still require a human voice test.

## 2026-12-31 AirPlay 1 (RAOP) receiver replaces Chromecast/CastV2

- Removed the abandoned Chromecast/CastV2 stack (`castv2.c`, `cast_media.c`, its headers,
  local HTTP media decoders `minimp3`/`dr_flac`/`stb_vorbis`, `_googlecast._tcp` mDNS and the
  WebUI Cast panel). The portal now shows an AirPlay receiver panel driven by the `airplay`
  diagnostics object; unsupported codec/rate/encryption/pairing errors are shown in the WebUI and
  written to UART logs.
- Added a LAN AirPlay 1/RAOP receiver: `airplay_proto.c` (host-tested base64, SDP/ANNOUNCE,
  RTSP header, RTP/control/timing parsing, challenge input, MAC device id/instance) and
  `airplay.c` (RTSP TCP 5000, UDP audio/control/timing, Apple-Challenge RSA signature, RSAES-OAEP
  session key, AES-128-CBC, ALAC via vendored `alac.c` or L16 PCM, 44.1 kHz -> 48 kHz output,
  PSRAM park ring, power set volume). `wifi_mgmt.c` advertises `_raop._tcp` port 5000 with AirPlay 1
  TXT records and instance `AABBCCDDEEFF@<device_name>` derived from the STA MAC.
- Same interaction rules as the earlier receiver: `ANNOUNCE` preempts an active turn/stage before
  taking the audio session; while AirPlay owns the session (`CONNECTING`/`PLAYING`/parked) the
  normal wake listener is disabled and the AirPlay-time AFE wake listener uses the AirPlay audio as
  its AEC reference; wake parks AirPlay (`PAUSED`, buffered PCM kept in a PSRAM ring), a spoken
  command ends the session and runs normal TTS, a silent/aborted turn resumes from the paused
  position. The wake task and AirPlay RTSP/timing tasks use PSRAM stacks so `wake_init()` still
  succeeds on the N16R8 internal-RAM budget.
- Host evidence: `test_airplay_proto` plus updated provisioning/HTML tests, full host suite 14/14
  PASS (`-Wall -Wextra -Wpedantic -Werror`). Firmware app-only flash (`0x30000`, NVS preserved):
  boot shows `AIRPLAY: RTSP listening port=5000 device_id=1C290423A6A8 name=yankivo`,
  `AirPlay mDNS: _raop._tcp port=5000 instance=1C290423A6A8@yankivo`, `Wake init ... result=0`,
  LED ready/blue. Device evidence: `/api/diagnostics` exposes `tcp_ready:true`; OPTIONS/GET
  `/info`/Apple-Challenge signature verified (RSA-2048 PKCS#1 v1.5 payload matches challenge+IP+MAC);
  L16 and AES-128-CBC sessions reach `PLAYING` and return to `IDLE` on TEARDOWN; pyatv 0.18 discovers
  `yankivo` over `_raop._tcp`, streams a local WAV to completion (`PLAYING -> IDLE`) and pause
  closes the session. AirPlay ALAC playback with a real Apple sender and the acoustic wake-word
  park/resume flow remain physical/manual tests.

## 2026-12-31 AirPlay `audio_busy` after the first voice playback (fix)

- **Reported problem.** From the iPhone 13 (iOS 27) AirPlay speaker picker the device appeared
  connected, but pressing Play failed with "Bağlanamıyor: 'yankivo' aygıtına AirPlay kullanarak
  bağlanmayı yeniden deneyebilirsiniz". `/api/logs` showed
  `AIRPLAY: ANNOUNCE codec=ALAC rate=44100 ch=2 bits=16 enc=aes` -> `SETUP` ->
  `AIRPLAY: error=audio_busy detail=audio speaker is busy with another session` -> `sender
  disconnected; session ended`; `/api/diagnostics` reported `receiver_state:"ERROR",
  error_code:"audio_busy"`.
- **Root cause.** `audio_airplay_session_start()` (`audio_product.c`) rejected the session when
  `s_tone_rx_task != NULL`. The persistent `product_rx` RX drainer is created lazily by the first
  wake chime/TTS playback via `product_start_rx_drainer()` and then stays parked on its command
  semaphore forever; after the device had played any sound once, every AirPlay RECORD was refused
  with `audio_busy` (and iOS dropped the connection). While AirPlay plays, its own wake capture
  task reads RX directly and `product_start_rx_drainer()` is not called, so the parked task is
  not an owner and never receives a command.
- **Fix.** `audio_airplay_session_start()` only checks `!s_ready || s_product_playing ||
  s_tone_worker_shutdown_failed`; an active voice/TTS playback still preempts/rejects AirPlay as
  before. In `audio_airplay_session_stop()`, `s_cast_stop` is set and any in-flight
  `audio_airplay_read_block()` completes before `product_stop_audio()` disables I2S
  (`s_cast_readers`), removing the spurious `i2s_channel_read ... The channel is not enabled`
  log after sender teardown.
- **Device evidence (N16R8, COM9 app-only flash `0x30000`, NVS preserved).** Clean build
  `yankivo.bin` 3,058,256 B, SHA-256
  `3E69F0F1E72DA844F3421372010269521AD3BBA9548F27BE627077BE2DC27C67`; host suite 14/14 PASS.
  Boot diagnostics `airplay IDLE, error_code ""`. After a wake-tone + TTS turn (the exact former
  failure trigger) a local RAOP client receives `OPTIONS/ANNOUNCE/SETUP/RECORD 200`,
  `/api/diagnostics` shows `PLAYING`, `CAST-PLAY result=0 dma_active=0`, `FLUSH/TEARDOWN 200`,
  `IDLE` with `error_code ""` and no `audio_busy` (repeat sessions, `connections` increments).
  An encrypted ALAC + AES-128-CBC session (RSA-OAEP session key against the receiver RSA key,
  uncompressed ALAC frames over RTP, `a=rtpmap:96 AppleLossless`, `a=aesiv`, `a=rsa aeskey`)
  also reaches `enc=alac ... enc=aes` -> `RECORD 200` -> `PLAYING encrypted:true` ->
  `CAST-PLAY result=0` -> `IDLE`; a pyatv 0.18 discovery finds `yankivo` on `_raop._tcp` port
  5000 and streams a local WAV to completion (`volume_db=-20.1`, `RECORD rtptime=0`,
  `CAST-PLAY result=0`, `TEARDOWN 200`, no I2S channel error). Real iPhone 13 AirPlay playback
  remains a physical/manual confirmation.

## 2026-12-31 AirPlay connected but silent: 4-byte RTP reads (fix)

- **Reported problem.** After the `audio_busy` fix the iPhone session stayed connected and
  "playing" with no error, but the speaker produced no sound. Earlier local tests had only
  checked protocol state transitions (`PLAYING -> IDLE`) and `CAST-PLAY result=0`, not decoded
  audio reaching I2S.
- **Root cause.** `ap_read_audio_udp()` (`airplay.c`) did `uint8_t *pkt = s_udp_pkt;` and
  `recvfrom(..., sizeof(pkt), ...)`. `sizeof(pkt)` is the pointer size (4 bytes on ESP32), so
  every UDP audio datagram was truncated below the 12-byte RTP header and dropped inside
  `ap_process_audio_packet()` / `airplay_rtp_parse()`. `CAST-PLAY ms=87765 dma_ovf=8774
  pcm_blocks=1` confirmed only preloaded silence was transmitted. The vendored ALAC decoder was
  itself verified separately with ffmpeg-encoded compressed frames (11 packets, 4096 frames each,
  44,100 samples decoded, peak 7999).
- **Fix + telemetry.** `recvfrom` now uses `sizeof(s_udp_pkt)` (2048 B). `AIRPLAY: session stats
  packets= ignored= frames=` is logged at session stop and `CAST-PLAY` now includes `dma_blocks=`
  and `pcm_blocks=` (non-silent TX blocks). Clean build 3,058,560 B, SHA-256
  `9B59E9DFE4010E7637F16EA24112A95160B4E0BBC979C3C0B8378A143D84CCAE`, host suite 14/14 PASS.
- **Device evidence (COM9 app-only `0x30000`, NVS preserved).** Local RAOP L16 session:
  `packets=93 ignored=0 frames=32484`, `pcm_blocks=74` (was 1). Encrypted uncompressed ALAC
  (352 frames/packet): `packets=100 ignored=0 frames=34948`, `pcm_blocks=80`. Both end
  `result=0`, `IDLE`, no I2S channel error. Real iPhone 13 audible output remains the physical
  confirmation.

## 2027-01-01 TTS choppy output on the new AP: lwIP TCP receive fix (fix)

- **Problem.** After the preceding telemetry, the long TTS answer from the local provider
  (35 s audio, 2.26 MB SSE) still reached the device with 13-27 s stalls
  (`TTS-RX read_ms=263188 read_max_ms=26875 stalls=46 stall_ms=248512 total_ms=268468`; client
  271 s vs 1.71 s from the laptop). The user asked to fix this state without an old-AP A/B.
- **Cause.** The lwIP TCP receive path could not sustain an AMPDU burst of a 32 KiB window
  (`TCP_WND=32768`, `TCP_MSS=1200` = ~27 segments): the per-socket TCP receive mailbox was 16
  slots (`recv_tcp()` returns `ERR_MEM` and stalls refused data when it is full), the
  out-of-order queue held only 4 pbufs and SACK was off, so after one lost Wi-Fi frame the
  following in-window segments were dropped and lwIP fell into RTO backoff.
- **Fix (S3 target, `sdkconfig.defaults.esp32s3`).** `CONFIG_LWIP_TCP_RECVMBOX_SIZE=32`,
  `CONFIG_LWIP_TCP_OOSEQ_MAX_PBUFS=12`, `CONFIG_LWIP_TCP_SACK_OUT=y`; moderate Wi-Fi RX pool
  `STATIC_RX_BUFFER_NUM=10`, `DYNAMIC_RX_BUFFER_NUM=48` (was 6/32; the earlier 16/64 pool
  starved internal RAM and is not used). `TX_BA_WIN/RX_BA_WIN=12`, `TCP_WND/SND=32768`,
  `TCP_MSS=1200`, `RTO_TIME=500`, UDP/TCPIP mailboxes unchanged.
- **Evidence (clean N16R8 build 3,066,144 B, SHA-256
  `F541235900B4B71E04C3074A8070F1E1134B6BD1DB6196A418B14EDAAF978E68`, OTA to `ota_0`
  `{"saved":true,"slot":"ota_0","bytes":3066144,"restart":true}`, `ota_state valid`).**
  Same long answer via `/api/tts-test/request`: client 1,692,204 B in **6.18 s** (was 271.32 s),
  largest gap 0.02 s; `TTS-RX: mode=panel bytes_in=2257993 reads=1103 read_ms=1024
  read_max_ms=2 stalls=0 stall_ms=0 open_ms=5 headers_ms=4 first_ms=314 total_ms=6104
  status=200` (was read_ms=263188, stalls=46). Playback path `/api/tts-test/play-request`:
  35.75 s for 35.25 s audio, `TTS-PLAY: ms=35243 dma_ovf=0 dma_active=0 result=0 dma_blocks=3525
  pcm_blocks=3522`, `PIPE: play-feed prime_ms=34 feed_wait_ms=0 feed_wait_n=0
  feed_block_ms=0 feed_block_n=0`. AirPlay regression: 10 s L16 `packets=1253 frames=441000
  skipped=0 CAST-PLAY result=0`; 12 s 125 pps `1500/1500 packets frames=528000`; encrypted
  ALAC+AES `frames=44100 pcm_blocks=101 CAST-PLAY result=0`. Boot/idle memory: internal_free
  144983/123039, internal_largest 49152/31744, psram_free 8207608/7411072; Wi-Fi link
  `bssid=70:b3:17:ec:ac:e1 channel=1 phy=ht20 rssi=-40 connects=1 disconnects=0
  beacon_timeouts=0`.

## 2027-01-01 TTS choppy output on the new AP: diagnosis telemetry (fix)

- **Reported problem.** With the device connected to a different AP than before (no serial
  console; device reachable only at `http://yankivo.local`), TTS output was heavily choppy
  while AirPlay was fine. The user asked whether the AP change/TCP buffering could cause it.
- **Measured evidence.** The Wi-Fi join already uses SSID with `WIFI_ALL_CHANNEL_SCAN` +
  `WIFI_CONNECT_AP_BY_SIGNAL` (no BSSID pinning), and the device was associated to the
  strongest `corpse` AP (RSSI -40; second BSS at -79). The laptop fetched the same 511-char
  provider answer in 1.71 s (SSE, 2.26 MB) while the device `/api/tts-test/request` needed
  228-271 s for 1.69 MB WAV (35 s of audio), with 13-27 s stalls; the pipeline log showed
  `TTS-PLAY ms=153164 feed_wait_ms=100912 feed_wait_n=47`. ICMP to the device was 2-44 ms
  (0% loss) and the AirPlay UDP session had `ring_underruns=0`, `resend=4`, `skipped=0`. So
  large TCP downlink bursts from the provider stall on the Wi-Fi path, not in playback.
- **Telemetry added (no buffer/priority change).** `/api/diagnostics` now has `wifi_link`:
  `valid`, `bssid`, `channel`, `rssi`, `phy` (negotiated PHY mode), `bandwidth_mhz`, `aid`,
  `connects`, `disconnects`, `beacon_timeouts`, `last_disconnect_reason`; `wifi_mgmt.c`
  captures `WIFI_EVENT_STA_CONNECTED`, `WIFI_EVENT_STA_BEACON_TIMEOUT` and logs the link /
  disconnect BSSID+RSSI. `llm_client.c` logs `TTS-RX: mode=panel|pipeline bytes_in=... reads=...
  read_ms=... read_max_ms=... stalls=... stall_ms=... open_ms=... headers_ms=... first_ms=...
  total_ms=... status=... err=...`, measuring only the provider `esp_http_client_read` time.
  Host test `test_provisioning` covers the appended object (valid link, disconnected link,
  NULL link, too-small buffer); host suite 14/14 PASS.
- **Evidence (clean N16R8 build 3,065,120 B, SHA-256
  `A81A423221E60870EF2EDD94F763206E606CA63BFF8F22DB1ACCBF78BE6CBAA1`; OTA push to `ota_1`
  `{"saved":true,"slot":"ota_1","bytes":3065120,"restart":true}`, `OTA image confirmed valid;
  slot=ota_1 result=0`). `/api/diagnostics`: `wifi_link {"valid":true,
  "bssid":"70:b3:17:ec:ac:e1","channel":1,"rssi":-40,"phy":"ht20","bandwidth_mhz":20,"aid":8,
  "connects":1,"disconnects":0,"beacon_timeouts":0,"last_disconnect_reason":0}`. Short panel
  TTS (411 KB): `TTS-RX: mode=panel bytes_in=548837 reads=268 read_ms=3715 read_max_ms=526
  stalls=1 stall_ms=526 open_ms=5 headers_ms=4 first_ms=232 total_ms=5110 status=200`. Long
  answer after OTA: client saw 1,692,204 B in 271.32 s with 8 gaps of 13.3-27.0 s;
  `TTS-RX: mode=panel bytes_in=2257993 reads=1103 read_ms=263188 read_max_ms=26875 stalls=46
  stall_ms=248512 open_ms=3 headers_ms=5 first_ms=277 total_ms=268468 status=200`. The device
  spent 248 of 263 s blocked in provider TCP reads: the AP/path TCP burst stall is confirmed.
- **Next.** A/B the same `wifi_link` + `TTS-RX` measurement on the previous AP; only then
  decide whether a TCP/lwIP/Wi-Fi buffer or A-MPDU tuning is justified (earlier RX buffer
  increases starved internal RAM and regressed the voice path).

## 2027-01-01 AirPlay fixes broke the normal voice path (fix)

- **Reported problem.** After the choppy-AirPlay changes the primary voice feature regressed:
  wake word was often missed, detected turns reached the LLM late, and TTS output was heavily
  choppy/unintelligible. The user asked for a 10-turn end-to-end test checking word-for-word
  transcript match plus an AirPlay correctness test.
- **Root causes.**
  1. `ap_task` (AirPlay RTSP/UDP) was left at priority 20 on core 1, the same core as the TTS
     pacer (`PIPELINE_TTS_TASK_PRIO=19`), the AirPlay TX pacer (19) and the wake/AFE worker (6).
     Even with no AirPlay client connected its 10 ms select loop (100 wakeups/s) preempted the
     TTS pacer and AFE work, producing choppy TTS and late wake/LLM handling.
  2. Wi-Fi RX buffers had been raised to 16 static / 64 dynamic during AirPlay tuning. Only
     ~133 KiB internal RAM is free after boot on N16R8, so internal largest free block fell
     from ~55 KiB to 20-31 KiB and one 10-turn run dropped a word in a turn; normal STT/TTS
     headroom was reduced.
  3. `ap_park_now()` published `s_parked=true` before releasing the audio session; with the
     new `s_cast_writers` wait, the wake chime started by the portal could race an AirPlay write
     still owning the speaker (`WAKE-TONE: start error=259`), skipping the chime/answer.
- **Fix.** `ap_task` runs at the original priority 4 with a 100 ms select sleep while idle;
  `ANNOUNCE` promotes it to 20, a parked session runs at 12 (below the TTS pacer 19), and
  `ap_session_stop()` demotes it back. Wi-Fi RX buffers restored to 6 static / 32 dynamic
  (`RX_BA_WIN=12`, `UDP_RECVMBOX=48`, `TCPIP_RECVMBOX=128`). `ap_park_now()` stops the TX pacer
  and calls `audio_airplay_session_stop()` before setting `s_parked`.
- **Evidence (clean N16R8 build 3,061,648 B, SHA-256
  `AC4BD1618B3EF05647C2A4A5775D14989C779C5042B4C6ADDD9CF1AC550A35E7`, app-only flash
  `0x30000`, NVS preserved; host suite 14/14 PASS).** Device boot: `internal_free=135715`,
  `internal_largest=31744`, AirPlay `IDLE`, `error_code ""`. Wake smoke PASS (first attempt,
  detected ~0.9 s into the wake WAV, tone/STT/pipeline/follow-up silent close/re-arm all true).
  10-turn acoustic content test PASS 10/10 (`content-ten-turn-1798817190852088800`): every STT
  transcript matched the spoken prompt word-for-word, answers non-empty with keywords, TTS
  `result=0`, `dma_active=0`, early SSE reuse, final 6000 ms silent window closed locally. Audible
  output check (`heard_check.py`, device `/api/tts-test/play-request` -> laptop mic -> device
  `/api/stt-test/request`) heard 4/4 answers correctly ("Ankara.", "24 saat." (spoken "Yirmi dört
  saat."), "Jüpiter.", "Kış mevsiminde hava genelde soğuk olur."). AirPlay: 10 s L16 stream
  `packets=1253 ignored=0 frames=441000`, `skipped=0`, `CAST-PLAY result=0 dma_active=0`; 12 s
  125 pps with resend server 1500/1500 packets `frames=528000`; encrypted ALAC+AES `frames=44100
  pcm_blocks=80`; 400 B stream 500/500. AirPlay wake park/resume acoustic test PASS: wake
  detected during AirPlay -> parked -> wake chime `result=0` -> STT/LLM/TTS `PIPE: done
  llm=200 tts=200`.

## 2027-01-01 AirPlay choppy/stuttering playback (fix)

- **Reported problem.** After the 4-byte RTP fix the iPhone 13 (iOS 27) AirPlay stream was
  audible but "incredibly stuttering/choppy". Local L16 125 pps tests measured 30-45% packet
  loss for 1.4 KB packets (2-7% at 400 B, 0% at 30 pps); `/api/logs` showed packets arriving in
  clumps with `rx_max_gap_us=110-317 ms` while in-device processing stayed fast
  (`proc_max_us=439`, `sel_max_us=12 ms`).
- **Root causes.**
  1. The RTSP/UDP task did both `recvfrom()` and blocking `i2s_channel_write()` in one loop, so
     I2S pacing stalled UDP reception. Fixed by a dedicated TX pacer task (`airplay_tx`, core 1,
     priority 19) popping decoded 48 kHz 10 ms blocks from a PSRAM jitter ring (`ap_ring_*`,
     guarded by `s_ring_lock`), priming 600 ms and writing silence on underrun so DMA never
     stops. `audio_airplay_write_pcm()` now tracks `s_cast_writers` so teardown waits for an
     in-flight blocking I2S write (plain volatile counters: `__atomic_*` builtins corrupted
     FreeRTOS lists on this port and crashed Core 0).
  2. Internal RAM exhaustion: N16R8 has only ~133 KiB internal heap free after boot; a
     64-buffer Wi-Fi dynamic RX pool (~100 KiB) starved it during playback (`int_largest=20 B`)
     and dropped large 1.4 KB audio frames. Settled on `DYNAMIC_RX_BUFFER_NUM=24`,
     `STATIC_RX_BUFFER_NUM=16`, `RX_BA_WIN=12`, `CONFIG_LWIP_UDP_RECVMBOX_SIZE=48` and
     `CONFIG_LWIP_TCPIP_RECVMBOX_SIZE=128` (the 16-slot tcpip mailbox is ~128 ms of RAOP audio).
     The RTSP/UDP task runs at priority 20 on core 1 (A/B on the same stream lost ~30% more
     packets when shared with the Wi-Fi task on core 0).
  3. Real Wi-Fi bursts still lose packets; implemented standard RAOP recovery: a 256-slot
     reorder buffer (`airplay_reorder_*` in `airplay_proto.c`, host-tested) re-orders late
     packets, requests missing ranges from the sender's control port with RAOP RESEND
     (`0x80 0xd5`, up to 8-packet chunks; wait 120 ms, retry 300 ms, give up/skip after
     1.2 s), accepts resent audio (`0x56` wrapper on the audio port, `0xd6` on the control
     port), and on a sender jump beyond the window drains playable buffered runs instead of
     discarding them. Session stats log `resend= resend_req= dup= seq_skips= skipped=
     wrap_drops= clears= cleared= int_min_free= int_largest= rx_max_gap_us= sel_max_us=
     proc_max_us=`.
- **Evidence.** Host suite 14/14 PASS (`-Wall -Wextra -Wpedantic -Werror`), including new
  reorder/resend/jump tests in `test_airplay_proto.c`. Clean N16R8 build `yankivo.bin`
  3,061,520 B, SHA-256 `4EAA48C7BF10559F5AE7AB65AB84701900AAB16D458683044A27553452E859F7`,
  app-only flash `0x30000` (NVS preserved). Local 10 s L16 stream with resend server:
  `frames=441000` (1250 x 352, all packets), `skipped=0`, `clears=0`; 12 s 125 pps run:
  1500/1500 packets, `frames=528000`, `skipped=0`; encrypted ALAC+AES session: `pcm_blocks=83`,
  `frames=36256`, `result=0`; 400 B stream: `packets=500 ignored=0`. Device boot
  diagnostics: `internal_free=118551 internal_largest=31744`, AirPlay `IDLE`, `error_code ""`.
  Live iPhone confirmation remains the physical/manual test.

## 2026-12-31 Memory-management refactor (N16R8 internal SRAM + 8 MiB PSRAM)

- **Reported problem.** On the 8 MiB PSRAM N16R8 board the ten-turn run stalled with
  `STT-REC: alloc failed part=ring-task ... int_free=66263 int_largest=9216`: internal SRAM
  fragmented below the 12 KiB STT upload stack because bulk CPU-only buffers (STT ring, HTTP
  bodies, transcript/answer/text, AirPlay statics) competed with DMA buffers, stacks and the
  AFE/WakeNet model. The requested arrangement could lower the STT budget below 70% if needed.
- **Memory plan (`firmware/main/memory_plan.c/.h`).** One policy: internal SRAM for DMA-visible
  buffers, task stacks that call NVS/flash code and small hot state; PSRAM-first
  (`memory_plan_alloc(..., MEMORY_PLAN_PSRAM_PREFERRED)`, internal fallback) for bulk CPU-only
  buffers; `EXT_RAM_BSS_ATTR` for large long-lived statics. `memory_plan_realloc` keeps the same
  policy for `text_shrink`/early-LLM growth. `memory_plan_stats`/`memory_plan_log("stage")` print
  `MEM <stage>: internal_free= internal_largest= psram_free= psram_largest= total_free=` at boot,
  after audio init, after portal+wake init and at every STT ring start.
- **Moved to PSRAM-first:** STT capture ring (`stt_ring_init`; capacity target now uses free
  PSRAM minus a 256 KiB reserve, candidates 131072..40960), pipeline TTS ring PSRAM blocks
  (`MEMORY_PLAN_PSRAM_ONLY`) with internal 4 KiB fallback, manual TTS play ring, all 16 KiB
  transcript/answer/text buffers (`portal_server.c` STT upload, `pipeline_run`, TTS/LLM/STT test
  panels, `turn.c`), HTTP config/backup/request bodies, JSON scan/escape/response copies, early
  LLM transcript copy, the legacy 192 KiB capture arena (`audio.c`) and AirPlay
  `s_stream.pcm`/`s_ring`. Marked `EXT_RAM_BSS_ATTR`: AirPlay stream/client/UDP/RTSP scratch
  (`airplay.c`), `audio_product.c` `s_ref_ring` (4 KiB) and `audio_thinking.c` `s_thinking`
  (~4.2 KiB). `free()` of these buffers uses matching `heap_caps_free()`.
- **STT budget.** `stt_budget.h/.c` lowered from 70% of free heap with no cap to 25% of free heap
  capped at 30 s (44 + 3000 x 320 = 960,044 bytes, rounded down to 10 ms blocks); still an
  allowance streamed through the ring, never a preallocation. Follow-up pre-roll is capped at the
  proven 40 KiB contract (1152 ms) even with the 128 KiB PSRAM ring: an uncapped pre-roll
  uploaded ~4 s of leading silence and the STT provider dropped the first word
  (`'yılda kaç ay vardır.'`, `'gün kaç saatten oluşur?'`). The wake path still latches WakeNet
  detection on the PSRAM-stacked wake task and starts the NVS-backed STT config load from the
  internal-stack main loop (`wake_take_detected`), avoiding the earlier `TG1WDT_SYS_RST`.
- **Diagnostics and host tests.** `ykv_provision_diagnostics_json` and
  `ykv_provision_diagnostics_airplay_json` accept an optional `ykv_provision_memory_diag_t`
  appended as `"memory":{"internal_free":...,"internal_largest":...,"psram_free":...,
  "psram_largest":...,"total_free":...}`; `test_provisioning.c` covers present/absent memory,
  all host tests build with `-Wall -Wextra -Wpedantic -Werror` and `ctest` reports 14/14 PASS.
  The follow-up timing extractor still finds the single 6000 ms contract, ring constants, ring
  trim and `PIPE: done` ordering unchanged.
- **Clean N16R8 build + app-only flash (`0x30000`, COM9, NVS preserved):** fresh build
  `yankivo.bin` 3,058,128 B, SHA-256
  `4DF90FAA42301E3B12AB24961765D2BDFD8C253B2B8344ADDA2DE6ACA066D8BE`. Boot diagnostics:
  `internal_free:132115 internal_largest:31744 psram_free:7434500 psram_largest:7340032`.
  `wake_smoke.py`: PASS (wake detected, wake tone `result=0`, STT upload 200, pipeline done,
  follow-up silent local close at 6000 ms, WakeNet re-arm).
- **Ten-turn acoustic acceptance run (10/10 PASS):**
  `D:\yanviko-work\ykv-10turn-20261231\content-ten-turn-1798742156330857300`
  (`report.json`, `report.txt`, `serial.log`, `events.jsonl`). Device STA `192.168.2.103`, COM9,
  saved NVS STT `manas` (`http://192.168.2.10:2101/v1`), LLM `openclaw/main`
  (`http://192.168.2.10:18789/v1`), TTS `oddadmix/tiny-voca-turkish` voice `tr_female`
  (`http://192.168.2.10:2102/v1`); no credentials recorded. Turn 1 API-start, turns 2..10
  automatic follow-ups. All 10 transcripts matched after Turkish case/punctuation
  normalization, all answers were non-empty and matched expected keywords, `PIPE: llm done`
  chars equalled UTF-8 answer bytes, early LLM/TTS reuse (`reused=1 mismatch=0`, `early=1`),
  `TTS-PLAY result=0`, `PIPE: tts bytes/samples failed=0 error=none`, `PIPE: done llm=200
  tts=200`; the final silent window closed locally at 6000 ms with `dropped=0`, no STT upload,
  `state:"idle", ok:true, no_speech:true` and no red LED. Every session logged
  `STT-REC: budget free=~8.19 MB pct=25 wav=960044 ms=30000`, `STT-REC: ring bytes=131072` and
  `MEM stt-ring: internal_free~111-115 KB internal_largest~19-32 KB psram_free~8.09 MB
  psram_largest~7.99 MB`, with 0 dropped capture blocks and zero `dma_active` overflow.
- **Notes/limits.** A test-harness change resolved missed status snapshots: earlier runs polled
  the device through mDNS `http://yankivo.local` (one ~2.8 s first resolution and 60-125 ms
  per-request) and occasionally missed the 1-3 s `pipeline tts` window, producing empty
  `answer` fields even though serial logs showed `PIPE: llm done`/`PIPE: done` with the full
  answer and audio; the run uses the device IP `http://192.168.2.103` directly. The AFE
  follow-up handoff (`FOLLOWUP: audio first-block handoff_ms~310`, `level=0 peak=0` on the
  first block) still shows ~270 ms from the internal AFE session open before the first block;
  the prompt WAV still captures cleanly with 0 dropped blocks. `dma_active=1` appears only on
  idle-eviction counters when the first answer fragment is short; `TTS-PLAY result=0` and
  sample counts matched every turn. This is acoustic loopback/command acceptance for one run,
  not long-soak H4/H5.

## 2027-01-02 Status LED vocabulary update (idle off, listening green, turn rainbow pulse)

- **Requested change.** Idle must not show a Wi-Fi ready LED (the blue state is removed). The
  rainbow pulse must no longer stop when TTS playback (`pipeline_tts_start()` / `PIPE: done`) ends
  and thinking stops; it must continue through the post-playback follow-up listening window and
  only end when the turn is actually closed. Follow-up listening uses solid green; a silent
  follow-up close turns the LED off.
- **Implementation.**
  - `status_led_pattern.h/.c`: `status_led_inputs_t` is now `{error, processing, listening}`;
    `STATUS_LED_MODE_BLUE` and `wifi_ready` are removed. Selection priority is error (red) >
    processing (rainbow pulse) > listening (solid green) > off. Mode names:
    `error/red`, `processing/rainbow`, `listening/green`, `off`.
  - `status_led.c`: `status_led_set_ready()` and `status_led_notify_wake_detected()` are replaced
    by `status_led_set_listening(bool)` and `status_led_set_processing(bool)`; no 5 s wake hold and
    no `ykv_thinking_active()` or Wi-Fi input to the LED task.
  - `portal_server.c`: wake/initial capture and the post-playback follow-up window set listening
    (wake capture after the acceptance cue completes; follow-up at the successful playback
    handoff). Capture end with accepted speech sets processing; `local_close`, silent follow-up
    close, Stop/declined follow-up and AirPlay preemption clear both. `pipeline_tts_start()` /
    `PIPE: done` do not touch the LED. `main.c` no longer calls the removed ready/wake notifiers.
  - `status_led_report_error()` and fatal error clear the listening/processing flags; red keeps
    priority until the transient latch is cleared.
- **Docs.** `firmware/README.md` LED table and `docs/architecture.md` status-indication paragraph
  updated; `tools/host-test/test_status_led_pattern.c` covers idle-off, listening green,
  processing rainbow pulse and priority.
- **Host evidence.** `gcc -std=c11 -Wall -Wextra -Wpedantic -Werror` build of
  `status_led_pattern.c` + `test_status_led_pattern.c` + Unity: **5/5 PASS**.
- **Build and OTA.** Clean N16R8 build (ESP-IDF v5.4.1, `MinSizeRel`, LTO, `-Werror`):
  `yankivo.bin` 3,066,160 B, SHA-256
  `1b14e07b041655df123ee0e1c7b046917bd59c09d1785406bcf12bfa462c248b`. mDNS unicast reply resolved
  `yankivo.local` to `192.168.2.103` (`_http._tcp` and `_raop._tcp` also present). `POST /api/ota`
  returned `200 {"saved":true,"slot":"ota_1","bytes":3066160,"restart":true}`; after reboot
  `/api/ota/status` reported `slot:"ota_1"`, `version:"b290736-dirty"`, `state:"valid"`,
  `pending_verify:false`, `next_slot:"ota_0"`, `slot_size:8257536`; boot log recorded
  `OTA image confirmed valid; slot=ota_1 result=0` and `STATUS-LED: onboard RGB ready
  gpio=38,48 channels=2`. Physical/visual confirmation of the revised LED states is not yet
  recorded.

## 2027-01-02 Wi-Fi / setup-AP LED indication

- **Requested change.** On boot, while a saved Wi-Fi target is not connected yet, the LED blinks
  blue; once the connection is established it shows solid green for 1 s once and then turns off.
  Whenever the `yankivo-setup` AP is broadcasting, the LED blinks orange in every condition.
- **Implementation.**
  - `status_led_pattern.h/.c`: additions to `status_led_inputs_t` (`fatal_error`, `setup_ap`,
    `wifi_connecting`, `wifi_connected_ack`) and modes `STATUS_LED_MODE_SETUP_AP_BLINK`
    (`255,128,0`, 500 ms on/off), `STATUS_LED_MODE_WIFI_CONNECTING_BLINK` (`0,0,255`, 500 ms
    on/off) and `STATUS_LED_MODE_WIFI_CONNECTED_GREEN` (`0,255,0`). Selection priority: setup AP
    (orange blink, in every condition) > fatal error (red) > one-shot Wi-Fi connected green >
    Wi-Fi connecting (blue blink) > transient error (red) > processing (rainbow pulse) >
    listening (solid green) > off. Transient join errors do not hide the blue connecting blink;
    fatal startup errors stay red.
  - `status_led.c`: the LED task reads `wifi_mgmt_ap_active()` and
    `wifi_mgmt_sta_connecting()`; `status_led_notify_wifi_connected()` arms the one-shot 1 s
    green acknowledgement (`STATUS_LED_WIFI_ACK_MS=1000`).
  - `wifi_mgmt.h/.c`: `wifi_mgmt_sta_connecting()` returns `s_has_target && !s_sta_connected`;
    `on_got_ip()` calls `status_led_notify_wifi_connected()` after stopping the fallback AP.
- **Docs/tests.** `firmware/README.md` LED table, `docs/architecture.md` and `docs/test-plan.md`
  updated; `tools/host-test/test_status_led_pattern.c` adds setup-AP orange blink, connecting
  blue blink, 1 s green ack and priority coverage. Host test
  (`gcc -std=c11 -Wall -Wextra -Wpedantic -Werror` + Unity): **6/6 PASS**.
- **Build and OTA.** N16R8 build (`MinSizeRel`, LTO, `-Werror`): `yankivo.bin` 3,066,528 B,
  SHA-256 `c63a27495d5f8a7143a3ab4037dd555bdeccba52a8a8afddb51a4d7e8755df43`. mDNS unicast
  `yankivo.local` → `192.168.2.103`; `POST /api/ota` returned
  `200 {"saved":true,"slot":"ota_0","bytes":3066528,"restart":true}`; after reboot
  `/api/ota/status` reported `slot:"ota_0"`, `version:"297ae1e-dirty"`, `state:"valid"`,
  `pending_verify:false`, `next_slot:"ota_1"`. Boot log recorded
  `STATUS-LED: mode=wifi-connecting/blue-blink r=0 g=0 b=255`,
  `STATUS-LED: mode=wifi-connected/green r=0 g=255 b=0` and, ~1 s later,
  `STATUS-LED: mode=off r=0 g=0 b=0`. Setup-AP orange blink was not physically observed in this
  run (the device has a verified Wi-Fi configuration and the AP is closed).
