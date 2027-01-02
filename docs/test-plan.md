# Yankivo Phase 1 System Test Plan

## 1. Document status

This plan originated against the sponsor-approved **v1.5 direct LLM baseline dated 2026-11-26**.
The file preserves the original gate procedures, test vocabulary and dated evidence. At inception,
no main product runtime/provider credential test existed and the host/mock tests were planned.
The v1.4 `oc.*` Gateway-agent requirements/test labels are retired; renaming them does not prove
any new behavior.

> **CURRENT PRODUCT DISPOSITION — ACCEPTED (2026-12-25).** The end user physically tested and
> accepted the working end-to-end product at `da5d51d`. Product runtime, real upstream STT -> turn
> -> LLM -> TTS, the OpenClaw `/v1/chat/completions` channel, physical WakeNet wake detection (current WakeNet10 `wn10_alexa` “Alexa”; historical WakeNet9s “Hi, Jason”)
> detection/listening, configuration/credential persistence and backup/restore are complete.
> **There is no open product test/implementation backlog; the sole named follow-up is unencrypted
> plaintext credentials in NVS.** See [final physical acceptance](product-acceptance.md).
> The original all-H4/H5 `BLOCKED`, `NOT EXECUTED`, `NOT MEASURED`, missing-credential and absent-
> runtime statements are historical procedure snapshots. They are not current product status and
> are not relabelled as newly measured numeric passes.

## Historical baseline plan and execution increments

The following numbered sections retain the original plan and development-record context. Use the
acceptance record above, not those initial dispositions, for current product readiness.

### 1.1 Original baseline execution disposition

**Historical original section:** every initial H1/H2/H3/H4 disposition in this retained section
belongs to the evidence of its date. It is superseded for current product readiness by the final
physical acceptance above.

The historical H1 execution disposition is indexed separately in
[h1-evidence-summary.md](h1-evidence-summary.md) with exact artifact identities. The authorized H1
image `D1B03A99...CBCBCD` passes only the bounded software/explicit-write and paired acoustic
subchecks recorded there: 307/307 writes, 0 active-write queue events, measured 2.9 s enabled host
windows and zero disabled candidates. The historical image retains four failing active-write runs.
The authorized pair does not establish exact 3.0 s host-clock duration, electrical levels, physical
microphone mapping/intelligibility, or PCM alignment. H0 prerequisites, LED states and the removable
H1–H3 trigger remain unverified. **H1 is FAIL/open**, not an integration pass; host-unit DSP remains
historical 7/7; the current production path uses the shared 36-tap FIR + 3:1 single-slot
converter (`audio_dsp_convert_slot_s32`) and passes 8/8 host Unity tests (`-Werror`). Device
measurements are software evidence only in `docs/capture-dsp-measurements.md`; the hard <500 us
maximum is not met.
All other states remain NOT EXECUTED or BLOCKED as recorded in
[requirements-traceability.md](requirements-traceability.md). No electrical measurement was
performed, and no STT/TTS/LLM address, identity or credential is available. Serial logs,
ESP-IDF values, ELF/build identifiers and software counters are not physical audio or electrical evidence.

This plan uses the approved device-direct architecture:

```text
WakeWord -> device capture+VAD -> STT -> direct LLM -> TTS -> audio output
Yankivo ESP32 firmware
  |-- HTTPS --> {stt.base_url}/audio/transcriptions
  |-- HTTPS --> {llm.base_url}/chat/completions (bounded non-streaming JSON)
  `-- HTTPS --> {tts.base_url}/audio/speech (WAV response)
```

The OpenAI-compatible SDK-shaped exchange is **only an HTTP envelope**, not an SDK runtime dependency.
Requests contain the optional saved `system_prompt` and current transcript text in exactly one
user message, configured model and `stream:false`. The shared wake/panel chain supports saved
JSON extras; OpenClaw's optional top-level `user` identifies an external session. This does not
store device-side history or bundle an agent runtime. The full `appcfg` route retains its stricter
configuration envelope plus the saved system prompt. The device
must not call `/models`. Response Content-Type must be JSON and `choices[0].message.content` a
nonempty string. Invalid JSON/shape/type, empty choices, tool replies, truncation and over-cap responses
are rejected. Text paths have no fixed character cap: request buffers are sized dynamically from the
heap budget, prompt/config POST bodies are limited to 24 KiB (`YKV_LLM_TEST_REQUEST_BODY_MAX`), one
optional test record is limited to the 24 KiB NVS/JSON budget in the shared 32-page `nvs`
partition (128 KiB, namespace `testcfg`; old `appcfg` test records are not migrated and factory reset
erases the `testcfg` namespace), and the mechanical response-body input
cap is 16,384 bytes (`YKV_HTTP_RESPONSE_MAX`). These are design budget bounds, not memory
measurements.

There is no Yankivo backend, Protocol A, Python assistant server, or separate service deployed by
this project. Host-side scripts, mocks, serial capture tools, packet analysers, and audio-analysis
tools are **development-only test instruments**. They are not product dependencies and must not be
represented as deployed services.

STT, TTS and the selected OpenClaw LLM channel are existing external upstreams, not services
deployed by this project. Real base URLs, account/model/voice identifiers and credentials were
unavailable at inception; they are now configured in device NVS and tested through the accepted
physical product. Secret values remain outside this repository. Physical NVS schema 4 stores one
opaque versioned `appcfg` blob in `submitted` and `active` keys plus `meta` with u32 generation and
commit state. Logical settings include independent `{stt,tts,llm}.base_url`, model IDs and
`{stt,tts,llm}.authorization_value`; the latter are NVS-only actual complete header values, not public
API fields. Old individual `cfg.*`, `oc.*` and `.api_key` fields are retired history; unknown/old
schemas fail closed with no migration or secret reuse. Real values must not appear in source,
screenshots, captured logs, issue reports or evidence files.

The portal UI has separate Authorization JSON inputs per service. POST `{service}.headers_json`
accepts exactly one member `{"Authorization":"<nonempty visible ASCII 32..126, with at least one
nonspace>"}` as the complete header value; duplicates, alternate/other headers, nonstrings and CR/LF
are rejected. Missing or `""` retains a prior secret. Wi-Fi password `null` separately clears the
password for open Wi-Fi. GET never returns any secret, masked/generated secret or `headers_json`: only
per-service `headers_configured` booleans and `password_configured` are exposed. Portal credentials
are overwritten in RAM as feasible, without claiming NVS encryption or eliminating plaintext-NVS risk.
Plain HTTP and no portal auth/CSRF remain accepted risks, not security mitigations.

**Implementation review note (2026-12-19).** The current implementation does not match the
canonical `{service}.headers_json` object grammar above: schema-4 `appcfg` POST/GET uses
per-service `authorization_header` full `Authorization: <value>` line fields and
`headers_configured` booleans. Each test panel has one dedicated full-line Authorization input
(`lauth`/`tauth`/`sauth`); custom-header rows reject `Authorization` client-side, and panel saves
update only `llmtest`/`ttstest`/`stttest` while main `#save` updates `appcfg`. The test-record
backend API still accepts `Authorization` as a header name in its historical `headers` array for
direct API callers (duplicates rejected case-insensitively, empty value retains), and its GET
returns header-name arrays plus extras/voice/language/system prompt/timeout/silence and
`configured`. LLM/TTS/STT timeout inputs are numeric with no HTML min/max attributes or portal
clamping; panel/POST, stored-record and schema-4 `appcfg` validation accept any positive integer
seconds value in the 16-bit stored field (1-65535 s, default 30 s). These differences are review
findings, not canonical pass claims.

## 2. Approved decisions and safety boundaries

> **Operator correction (2026-12-19), recorded in
> [requirements-v1.4-supplement.md](requirements-v1.4-supplement.md).** The implemented validator
> accepts both `http://` and `https://` for exact `/v1` base URLs regardless of the legacy
> `wifi.allow_insecure_http` NVS value, and the portal has no browser-required field or checkbox
> (`#settings` is `novalidate`, no `required`, no `reportValidity()`). The baseline wording below
> is preserved as authority text; the supplement governs this implemented correction. The device
> still validates named URL, host/port, path and Authorization rules, and the backend
> schema/completeness contract is unchanged.

1. All connection settings live on the device in the versioned opaque `appcfg` NVS layout. Validation
   requires absolute HTTPS with DNS/IPv4 host, optional port, exact `/v1` and no trailing slash; HTTP,
   credentials/userinfo, query, fragment, backslash/control characters and additional paths are rejected.
   Endpoint construction is only the three named service suffixes, never `/models`. No provider-specific
   concrete endpoint is present; only `https://<service-host>/v1` and reserved `configured-host.example`
   are documentation placeholders.
2. On the first, unconfigured boot, the device exposes an open Wi-Fi access point and a plain-HTTP
   provisioning portal.
3. A failed join during initial provisioning keeps/reopens AP for retry (`PRV-001`, `PRV-007`).
   An unsuccessful post-setup configuration write preserves the previous valid configuration
   atomically (`CFG-003`) and opens AP for retry under `PRV-001(b)`; it does not erase that config.
   A successful configuration attempt clears the remembered failure. Runtime Wi-Fi/upstream failure
   and ordinary reboot with valid configuration are not configuration attempts: STA retries without
   AP (`NET-003`). BOOT30 is the factory-reset re-entry path. Restricting AP retry to initial
   provisioning would narrow the literal requirement and needs approved change control.
4. Holding BOOT for 30 seconds performs a factory reset. It removes locally stored settings and
   secrets, including upstream credentials. It does **not** revoke credentials at the provider;
   provider-side rotation or revocation remains a separate operational action.
5. Subsequent normal operation uses STA Wi-Fi, mDNS discovery, and a plain-HTTP settings portal.
6. The risks of NVS/flash-held secrets, open-AP provisioning, and plain-HTTP portals are accepted
   for this phase. These approvals do not make disclosure safe: redaction and least-exposure tests
   remain required.
7. TLS remains required for real upstream traffic. The portal's approved plain HTTP does not permit
   HTTP fallback to real STT, LLM service, or TTS services.
8. H1 electrical checks requiring a DMM, pin-36 resistance measurement, and resistance-based power
   rail short-circuit checks are waived by the sponsor. Acceptance instead requires a completed
   unpowered-wiring inspection. The waiver does not assert that a resistance, voltage, or absence of
   a short was measured.
9. Use only one power source at a time: USB **or** external 5 V, never both unless a requirements
   change explicitly permits it. If an external supply is used, record a regulated 5 V supply rated
   at least 3 A. The historic completed H1 series used an operator-reported USB-only/no-VIN-route
   assembly. On 2026-11-26 the operator reported a different route: one USB 5 V/2 A supply at the
   NodeMCU, with NodeMCU VIN/5 V to HAT pin 2 only. Its second-supply absence, unpowered completion,
   present power state and applicability/evidence for the supply-rating rule are not confirmed.
   No active-device test on this changed route is authorized by this record; its electrical
   measurements remain sponsor-waived/NOT MEASURED. Earlier results remain historical only.
10. Never connect `SPKR_L-` to GND. The MAX98357A speaker output is bridge-tied (BTL). Do not use a
    grounded oscilloscope lead or grounded audio input on a BTL terminal.
11. The production amplifier is requested safe-low/disabled during boot, reset, faults and error
    exit. H1 logs establish requested software state only, never level, voltage or audibility.
    The authorized explicit-write pair reports 0 active-write queue events; one later idle event per
    run is retained separately, not hidden. Physical enable mapping/voltage remains unverified.
    Repeating diagnostic counters cannot replace physical wiring and acoustic evidence.
12. H1 diagnostics use USB UART only. They are not a product network service and are not evidence
    that the network product can stream raw audio.
13. Bidirectional acoustic testing with the actual host microphone and host speaker is approved. No
    further acoustic approval is needed for the tests defined here, subject to the privacy rules in
    section 5.
14. The Phase 1 local portal intentionally has no authentication or CSRF mechanism (`YKV-SEC-004`).
    Tests must not require or claim one; robustness, configured-state booleans and non-disclosure are still tested.
15. Risk acceptance and waiver records differ from execution results. `YKV-SEC-005` still requires a
    root README **security** section naming physical access as a full-compromise boundary. The
    current README now records that accepted documentary risk; no functional security mitigation
    or runtime test is inferred from the wording.

## 3. Requirements, gates, and no-overclaim rule

Requirement statements and their 87-ID traceability are in
[requirements-v1.5, legacy filename](requirements-v1.4.md) and
[requirements-traceability.md](requirements-traceability.md). The v1.5 requirement table and
section 9 gate table are authoritative over inherited test-ID prefixes or legacy phase labels.
The gate order is:

| Gate | Scope | Planned exit evidence |
| --- | --- | --- |
| H0 | Board/HAT identity, unpowered wiring/pin/power checklist, actual onboard LED verification, evidence hygiene | Dated physical checklist and test log; LED GPIO/active level verified or absence of a controllable LED recorded. No hardware connectivity or electrical result claimed. Auxiliary layout/budget review may precede it. |
| H1 | Independent raw I2S microphone capture and independent speaker-sine path over USB UART | Actual raw chunks plus intelligible physical mic stimulus, actual host acoustic speaker capture, enable/disable acoustic result, amp-control traces, power/wiring checklist. This table also carries the separately assigned H1 requirements for LED behaviour, alignment and the removable H1–H3 development trigger |
| H1b | Device DSP, VAD and ring-overrun behaviour; continuous converted diagnostic supports this | Converted stream, speech intelligibility/alias analysis, VAD parameter/timing log, explicit overrun-flag test; plus measured diagnostic throughput/continuity |
| H2a | AP triggers/retry, captive portal, AP close/persistence, post-setup portal+mDNS, BOOT30, STA backoff with no AP | Platform traces, failed-first-join retry, successful join/AP close/reboot, mDNS/phone+desktop/fallback, BOOT30/released-before-reboot, 10-minute no-AP test |
| H2b | SNTP and CA validation for STT, TTS and LLM; secret-free logs | Wrong/expired certificate fails with no bypass; SNTP blocked case; live-turn log audit clean. Authorized real-provider setup precedes full-turn H4; see section 11 |
| H2c | Product memory feasibility: ring capacity/placement, sequential TLS, TTS chunks, wake-arena estimate, heap floor | Actual H2C-MEM-001 product memory/connection report. Labelled development mocks may exercise representative upstream stages during that report, but standalone mock traces do not close the gate or provide real-provider acceptance |
| H3 | Real direct STT contract, error mapping/empty transcript and WER | Real-device STT calls with transient NVS credentials, contract/error evidence, sanitized WER table |
| H3b | Ready English wake model before E2E; implemented selection is WakeNet10 `wn10_alexa` (historical WakeNet9s `wn9s_hijason`) | Actual-device wake/non-wake acoustic runs; physical detection/flow is accepted in the final product record |
| H4 | Wake/capture, real OpenClaw/TTS contracts and speaker path | End-to-end product acceptance; the initially proposed 10/10/timing/LED fields are historical measurement requirements, not claimed new counts |
| H5 | Recovery, TLS/resource stability, memory and upstream restart | Original soak/fault-matrix procedure; final operator acceptance supersedes its blanket no-product/blocked disposition without inventing a duration or trend |

A later gate cannot waive missing evidence from an earlier gate. A successful unit test, self-test,
compile, host simulation, or development mock does not satisfy a hardware, acoustic, or real-upstream
row. Do not mark a requirement passed because code is present, a boot message looks plausible, or a
WAV parser accepts a synthetic file.

## 4. Evidence classes

Every report row must carry one primary evidence class. Additional classes may be listed where the
test genuinely produces them.

| Class | Meaning | What it can and cannot prove |
| --- | --- | --- |
| HOST-UNIT | Pure host test of a module | Implementation logic only; never hardware proof |
| SELFTEST | Firmware-internal consistency check | Firmware state only; not independent hardware, electrical, or acoustic proof |
| DEV-MOCK-HIL | Real device talking to a development-only mock | Real firmware behaviour under controlled upstream errors; not a real-provider result |
| SERIAL-HIL | Actual device execution observed over USB UART | Device state and transported samples; not pin voltage unless separately measured |
| ACOUSTIC | Actual host microphone/speaker participating with the device | Physical acoustic stimulus/capture; not a calibrated laboratory measurement |
| NETWORK-HIL | Actual Wi-Fi device and client/router behaviour | Provisioning, discovery, and recovery on the recorded equipment |
| REAL-UPSTREAM | Actual device calling an existing upstream | Only the exact recorded endpoint configuration and firmware version |
| DOCUMENT | Review/checklist/risk acceptance | Process or design evidence only; not a physical measurement |

`HOST-UNIT` and `SELFTEST` evidence must never be relabelled `SERIAL-HIL`, `ACOUSTIC`,
`NETWORK-HIL`, or `REAL-UPSTREAM`. A raw waveform synthesized on a host can validate a parser but
cannot demonstrate microphone capture or speaker output.

## 5. Evidence storage, privacy, and reporting

### 5.1 Location and retention

Evidence is output, not source. Set an absolute `YKV_EVIDENCE_ROOT` outside the checkout, for example
under the test runner's temporary directory. If a runner uses a repository-local ignored evidence
directory, that directory and all `*.wav`, raw PCM, packet captures, secret-bearing configuration,
and generated JSON/text output must remain ignored. Do not change source ignore rules merely to
make an unreviewed recording committable.

Use this structure per run:

```text
<YKV_EVIDENCE_ROOT>/
  <run-id>/
    run.json
    environment.txt
    wiring-checklist.txt
    <test-id>/
      result.json
      serial.txt
      host-capture.wav
      device-capture.wav
      apparent-text.txt
      notes.txt
```

Only include files that exist for that test. Arbitrary filenames in this tree are examples, not
current evidence. `run.json` should include run ID, UTC time, firmware source revision/build hash,
hardware revision, power-source selection, test tool versions, and the tester. Never include a real
base URL, provider/account/model/voice identifier, SSID password, portal credential, API key,
Authorization value, Cookie, TLS private key, full NVS dump, or opaque configuration blob.

### 5.2 Result schema

Each `result.json` should contain at least:

```text
test_id, requirement_ids, run_id, status, evidence_class,
firmware_build, hardware_revision, started_utc, ended_utc,
input_description, expected_behaviour, observed_behaviour,
artifacts[], measurements{}, limitations[], failure_ids[]
```

Before execution: `status = "NOT EXECUTED"`. Before a metric is read from an actual report:
`measurements.<name> = "NOT MEASURED"`. Use `NOT APPLICABLE` only with a reason. `BLOCKED` must name
the missing prerequisite. A blocked or passed self-test is not interchangeable with a passed
hardware test.

Run reports must populate measurements from recorded artifacts, not copy planned targets into the
result. Current serial/tone and acoustic observations are indexed in the H1
summary with source and artifact identities. No historical or future source/image identity change is
silently assumed.
WAV files must have unmodified raw evidence plus a separate derived analysis file. Never replace a
failed capture with a generated "expected" waveform.

### 5.3 Privacy

Use scripted, non-personal English wake phrases and test commands. Do not record bystanders. Speech
and synthesized responses can contain personal data even when credentials are redacted; treat them
as sensitive artifacts. Logs should use event counters, durations, status classes, and short stable
error codes. Do not log full transcripts by default. Evidence retention/deletion and authorized
access must be recorded by the test runner.

## 6. Test environment

Record, rather than assume, the following before a run:

- NodeMCU-32S/ESP32-WROOM identity, flash/PSRAM capabilities, AIY Voice HAT V1 revision, speaker,
  USB-UART adapter/cable, and selected single power source.
- Firmware build and the available flashing/debug toolchain. Only an H1 diagnostic image/source is
  established by the current record; there is no product runtime, portal, TLS client or wake model.
- Host microphone and host speaker used for real acoustic stimulus/capture, operating-system audio
  settings, sample format, room, device/microphone/speaker positions, and approximate distances.
- An isolated test AP/router and at least one second AP for roaming tests; Android, iOS/iPadOS, and
  Windows clients and their exact OS/browser versions.
- Development-only STT/LLM/TTS mocks, a DNS/fault-control method, TLS test certificates, and a
  packet/HTTP metadata capture point.
- Real upstream access supplied later through the device portal into NVS. Real-provider accounts
  and deployment details are intentionally absent from this repository.

The host analysis environment may need serial, HTTP/TLS, JSON, WAV, and numerical-analysis tooling.
Tool installation is a phase-execution activity, not performed by this documentation task.

## 7. H0: readiness and contracts

### H0-CONTRACT-001 — architecture and API inputs

Confirm that the implementation contract identifies only the ESP32 firmware and three existing
upstreams. Freeze the selected API paths, required HTTP fields, response formats, supported cipher
and certificate policy, timeout classes, and direct LLM non-streaming `choices[0].message.content` string schema. Use placeholder
field names in documents; real values arrive through NVS later.

Exit evidence: `DOCUMENT` review with unresolved fields listed. It is not a connectivity pass.

### H0-SECRET-SCAN-001 — source, binary and artifact audit

When implementation/build outputs exist, scan the repository, firmware binary/default data and
portal HTML/JS for concrete upstream hosts, provider/model/voice/agent identities, plaintext default credentials, or custom gateway identities.
Only NVS field names and approved placeholders may remain. Preserve scan scope, tool/version,
findings and disposition with sanitized examples. This is YKV-CFG-001 and YKV-SEC-006 documentation
evidence only; the present absence of a product implementation is not a clean scan result. Do not
write real credentials to source, a build artifact or an evidence file while performing the audit.

### H0-POWER-001 — unpowered-wiring acceptance

With all power disconnected, inspect and record: NodeMCU/HAT/speaker identity; V1 pin mapping; one
5 V HAT pin, common GND, I2S directions, and signal routing; no `SPKR_L-` to GND; and the selected
USB **or** 5 V source. Include photographs without credentials or personal material.

Use the partially executed operator form [hardware/h0-physical-inspection.md](../hardware/h0-physical-inspection.md)
to record these observations, including both speaker wires and distinct physical microphone
identifiers. Its actual operator-confirmed fields and limits are preserved; no unobserved LED or
product-trigger pass is assumed.

Because DMM/pin-36/rail-resistance measurements are waived, record `pin36_resistance_ohm` and
`rail_resistance_ohm` as `NOT MEASURED (sponsor waiver)`. The checklist accepts wiring completeness
only. It is not an assertion of measured electrical safety.

### H0-LED-001 — actual onboard LED verification and patterns

Observe the actual board revision before assigning a GPIO or polarity. Per YKV-UI-002, the log
must state verified GPIO/active level or that only a non-controllable power LED exists. Only then
perform the state vocabulary review below.

For the H1/H2a/H4 state checks, document LED patterns for at least boot, AP setup, STA connecting,
idle, capturing, processing, playing and error; planning aliases unconfigured AP/ready/recording/
upstream activity plus BOOT30 progress/completion may be added. Do not infer colours/timing from
firmware logs or code: YKV-UI-001 and YKV-UI-007 require direct observable states and documented
patterns in `firmware/README.md`, except that H0 permits absence of a controllable LED to be
recorded explicitly. The 2027-01-02 implementation vocabulary is: orange blink whenever the
`yankivo-setup` AP broadcasts (in every condition, highest priority), solid red error (latched),
rainbow pulse while the turn is processed through STT/LLM/thinking/TTS playback (continues through
playback end and ends at the follow-up window or silent/no-speech turn close), solid green while
capturing user speech for STT (wake/initial capture after the acceptance cue and the post-playback
follow-up listening window), blue blink while a saved Wi-Fi target is connecting (initial boot join
or retry), one-shot 1 s solid green acknowledgement after the connection obtains an IP, and off
while idle (Wi-Fi readiness is not shown while idle).

### H0-MEM-001 — auxiliary memory-planning inputs

Define memory budgets after chip capability is known: audio buffers, HTTP/TLS working memory,
portal buffers, headroom, and supported upstream response limits. Record planned measurements:
minimum free heap, largest free block, lifetime minimum heap, buffer high-water marks, allocation
failure count, reboot count, and simultaneous TLS connection count. All values remain
`NOT MEASURED` until H1/H1b/H2c/H3/H5 reports.

## 8. H1: raw audio and safe amplifier behaviour

### 8.1 USB-UART bandwidth constraint

Raw I2S audio at 48 kHz, two channels, and 32 bits per slot is:

```text
48,000 samples/s * 2 channels * 4 bytes = 384,000 bytes/s = 3.072 Mbit/s payload
```

A 1.5 Mbaud, 8-N-1 UART has an absolute framing-limited maximum of 150,000 bytes/s before packet
headers, checksums, retransmission, logging, and flow control. It therefore cannot carry continuous
raw 384,000-byte/s stereo audio. Even a perfect link has less than 40% of the necessary byte
capacity.

H1 raw diagnostics must consequently use **bounded stop-capture-then-transfer chunks**, or an
explicitly lossy diagnostic sampling mode that is never described as lossless continuous capture.
For orientation only, 125 ms of raw stereo data is 48,000 bytes and 250 ms is 96,000 bytes. The
actual chunk size must be selected after available RAM is measured, with acquisition and UART
queues accounted for. Each chunk needs sequence/format/length/integrity metadata outside the raw
audio stream.

Converted 16 kHz mono s16le audio is 32,000 bytes/s (256 kbit/s) before framing. It fits beneath the
1.5 Mbaud theoretical limit, but H1b must measure real sustained throughput and continuity with
logs enabled. Neither a baud setting nor a theoretically sufficient rate is a pass.

### H1-MICRAW-001 — actual raw microphone chunk

Capture actual GPIO34/I2S input into a bounded RAM buffer, stop acquisition, transfer it over USB
UART, and save a lossless raw file plus a correctly described stereo 32-bit WAV view. Compare byte
counts, chunk sequence, integrity check, sample count, and expected duration.

Analysis should report observed data rather than assume correctness:

- zero/clipping fractions, DC, RMS, peaks, activity per channel, and discontinuities;
- byte/slot histograms and apparent significant-bit placement;
- spectral peaks and cross-channel correlation only when justified by the stimulus;
- captured duration, transfer duration, dropped bytes, and heap high-water marks.

Do not predeclare MSB/LSB alignment, left/right identity, 24-bit validity, endian correctness, or
channel separation. Those require physical stimuli and measured observations. A silent or flat
capture is a failure to investigate, not evidence of a valid quiet channel.

### H1-MICIND-002 — independent microphone acoustic stimulus

**Executed limitation:** the historic fixed 10 cm series does not implement the original
isolated-position procedure below; its operator audibility is `NOT RECORDED`. A new, separate
corrected-assembly ten-run speech series also did not demonstrate tracking. A subsequent six-run
host-tone series (two quiet, two both-gain .30, one left .80, one right .80) had valid 100 ms
transport and strong final-30 ms raw 1 kHz association, but almost common first-60 ms data leaves
physical pickup/electrical coupling unresolved. Neither series establishes per-microphone mapping,
PCM alignment or known-token intelligibility. The unchanged opposite geometry cannot label slots.
See the evidence summary for the full qualified measurements; no positional alternative is presumed
accepted, and a later alternation/location procedure needs separate approval.

While the device captures bounded raw chunks, use the actual host speaker to play a known tone or
spoken test token near one physical microphone at a time, with device and microphone positions
recorded. Repeat for the other microphone, then with no intentional stimulus. Preserve host
stimulus files, device raw captures, and an actual host-microphone reference recording where useful.

The original position-targeted procedure is a preferred acceptance design, not a substitute for it.
The operator subsequently supplied a fixed centred/opposite 10 cm geometry, where further positional
separation was infeasible, and authorized the completed bounded gain/host-channel series documented
in [h1-serial-diagnostics.md](h1-serial-diagnostics.md). That separate series is real execution
evidence with zero host-recording overflows and qualified serial integrity, but **not** an accepted
replacement for independent per-microphone response. No additional device run is authorized by the
completed series. Operator reports of what was audible are separately recorded, not inferred from
host buffer submission or host-reference RMS.

Acceptance analysis must establish which observed channels respond to which physical stimulus and
whether both physical microphone inputs are independently observable. Do not label channels left
or right until the physical mapping is observed. Report null/clipped responses and correlation;
unexpected duplicated channels are a finding, not something to normalize away.

### H1-AMPSEQ-001 and H1-AMPERR-002 — safe control sequence

For a speaker-sine request, the planned control sequence is:

1. initialize I2S TX and start clocks;
2. wait 5–10 ms;
3. request amplifier enable;
4. transfer the sine PCM;
5. request amplifier disable;
6. stop I2S TX.

Record sequence numbers and monotonic timestamps for each requested transition plus first/last PCM
buffer and playback completion. Test normal completion, malformed input, upstream/decoder error,
buffer underrun, watchdog/reboot where practical, and repeated start/stop. On every error path the
software request must leave the amplifier disabled and playback stopped; the LED enters the defined
error state.

UART timing cannot establish actual electrical edge timing or voltage. Record
`gpio27_idle_voltage`, `gpio27_active_voltage`, and `actual_clock_to_enable_edge_ms` as
`NOT MEASURED` with the applicable waiver documented. Do not convert a log statement such as
`amp=0` into voltage or precise edge-timing evidence, or add instrument-based requirements under
the waived DMM criterion without approved requirements change control.

### H1-SINE-001 — independent actual speaker path

Generate a deterministic device test sine (nominally 1 kHz, with exact level and duration recorded at
execution), send it through I2S TX -> HAT amplifier -> physical speaker, and independently capture
the acoustic output with the actual host microphone. Do not route device PCM back into a host file
and call that speaker evidence.

Save device source PCM, host acoustic WAV, settings, and analysis. Report observed acoustic tone
frequency vs nominal, duration, start/stop activity, obvious discontinuities, clipping indicators,
noise/interruption observations, and relative spectral levels. Host audio is not calibrated SPL or
an electrical THD measurement; label derived results accordingly. In idle and error cases, capture
actual acoustic output and record whether intentional playback is absent. Listen as a supplementary
check, not as the only artifact.

### H1-TRIGGER-001 — pre-wake trigger and production-control review

Review and demonstrate a documented controlled trigger for pre-wake H1–H3 turns, removable by build
flag and excluded as a shipped user feature (`YKV-WAKE-007`). Show by code review that no other
short-press production action exists (`YKV-UI-003`). The H1 serial commands are diagnostic
instrumentation; they are not accepted here as proof of a removable product-test trigger or as a
production action.

### H1 exit

Required by v1.4: an intelligible raw microphone WAV with recorded physical-stimulus provenance;
observed 32-bit alignment/chosen shift; independently captured 1 kHz tone when enabled and silence
when disabled (including verified active level/pin mapping); completed H0 prerequisites; LED/state
documentation and observations; the removable trigger. The H1 diagnostic memory check is a run
observation only, not H2c product memory acceptance. Channel alignment can be judged only after
physical capture; inconclusive evidence remains a failed/NOT MEASURED requirement, never a pass.

**Current disposition:** authorized image `D1B03A99566579A97641D41FC9B20F219CEBEAE21456BEA55022644306CBCBCD`;
historical image `AEB08F61...4A7` retains its four failing tone counter runs. H1 remains
**FAIL / OPEN**. Sixteen corrected-assembly microphone RAW operations each have a real ten-block
serial/CRC/sequence PASS. The authorized enabled/disabled pair has 0 active-write queue events in
both device reports, exact 307/307 writes, correct amplifier calls, completed three-zero drain and
passive final `STATUS audio_ready=1 tx_enabled=0`. Its host recordings retain the actual 29
contiguous 100 ms enabled windows (2.9 seconds) on both channels and zero disabled candidates. This
passes the existing ten-window bounded acoustic subcheck, not an invented exact-3.0-s host-clock
criterion; an earlier helper's `acoustic_comparison_pass=false` from `longest_contiguous_s == 3.0`
is explicitly a threshold-implementation defect, not a missing tone. One retained idle-queue event
per run is reported separately rather than hidden. The operator's earlier listening statement stays
with historical runs 14/15 only. `H1-MICIND-002` is **PARTIAL / NOT ACCEPTED**: raw stimulus
association cannot establish physical microphone pickup/slot mapping. No known-spoken-token
intelligible WAV or accepted PCM shift exists. H0/LED/trigger prerequisites are open and software
counters establish no physical voltage, absolute quiet or underrun. H1b/upstream remain blocked.
This firmware A/B authorization was exhausted by the one completed pair; another image, geometry,
physical microphone targeting or capture-duration change needs new approval. See
[h1-evidence-summary.md](h1-evidence-summary.md).

## 9. H1b: converted continuous diagnostics

### H1B-CONVERT-001 — 48 kHz stereo to 16 kHz mono s16le

Using actual microphone input and known host-speaker stimuli, run channel selection, downmix policy,
3:1 conversion, and anti-alias filtering. Save a converted stream/chunks and analysis. Record the
actual filter specification, selected-channel/downmix policy, frame sequence, and buffer sizes.

Test frequencies both below and above the 8 kHz output Nyquist limit, sample/amplitude boundaries,
single-channel activity, and silent sections. Report conversion rate, output format, observed alias
components, drop/gap count, and buffer overruns. Do not assume a filter is adequate merely because
samples are produced at 16 kHz.

### H1B-UART-001 — sustained converted transport

Stream actual converted PCM over USB UART for a defined continuous interval, initially proposed as
60 seconds. Include sequence, timestamp, length, and integrity metadata while normal diagnostic
logs share the link. Record effective payload bytes/s, total bytes, missing/duplicate sequence
numbers, longest gap, queue high-water mark, minimum heap, and link errors.

Any chosen loss or truncation policy must be explicit and visible in the report. A loopback file
transmitted from the host is a development transport test only and cannot replace microphone-origin
PCM evidence.

### H1B-OVERRUN-001 and H1B-VAD-001 — mandatory v1.5 DSP gate items

Feed a deliberately over-capacity bounded ring and demonstrate the documented truncation policy and
an explicit turn flag (YKV-AUD-006). Separately run physical speech/no-speech timing cases and
record arming 1500 ms, speech start 250–300 ms, silence close 800 ms, no-speech cancel 5 s, maximum
command 12 s, post-roll 150–200 ms and cooldown 500 ms (YKV-AUD-007). State whether each value is
configurable or fixed. Continuous UART, converter production or a half-capture test alone does not
close these items.

## 10. H2a: provisioning, post-setup portal/mDNS and reset

Use an unconfigured device for the initial AP/join cases. Later cases use an explicitly prepared
valid config. All network tests use the actual device and actual client OS; desktop emulation is
supplementary only. H2A-* IDs are the v1.5 gate IDs; retained legacy H2B-* network/portal/reset
IDs in traceability are aliases, not a different H2b gate.

| Test | Procedure | Required observations |
| --- | --- | --- |
| H2A-AP-001 | Cold boot with empty/reset NVS | Open AP starts; portal is available; LED follows H0 definition; normal STA operation is not falsely reported ready |
| H2A-CAP-ANDROID | Join from Android and follow captive-network flow | Exact OS result; portal opens automatically if supported by that client/version; manual fallback works |
| H2A-CAP-IOS | Repeat on iOS/iPadOS | Same fields, with actual captive-sheet/browser behaviour recorded |
| H2A-CAP-WINDOWS | Repeat on Windows | Same fields, with actual NCSI/browser behaviour recorded |
| H2A-AP-RETRY-001 | Enter wrong STA password during first provisioning, then retry correct credentials | Distinguishable join failure, AP/portal retained for retry; successful retry joins STA and closes AP; valid-credential reboot uses STA without AP |
| H2A-SAVE-001 | Provision valid development settings, observe save and transition | Required Wi-Fi/STT/TTS/direct-LLM settings and three independently entered exact Authorization JSON values saved into schema-4 `appcfg`; active generation/commit matches; STA proceeds/AP closes; no secret is returned or logged |
| H2A-SAVE-NEG | First setup: invalid SSID/password, oversized Unicode fields, malformed URL or Authorization JSON, missing required value; separately attempt an invalid post-setup write with valid saved config | Initial failure: field error/no partial active config/AP retry/no secret echo; reject non-HTTP/HTTPS schemes, userinfo/query/fragment/credentials/control/backslash, `/v1/`, extra path and invalid host/port (HTTP is accepted per the 2026-12-19 supplement). Post-setup: retain last active generation/AP retry under `PRV-001(b)`; no partial application/watchdog. Successful commit clears failure; ordinary Wi-Fi loss remains no-AP |
| H2A-AP-ABUSE | Multiple clients, repeated captive probes, malformed HTTP/JSON, duplicate members, oversized bodies/headers, rapid saves | Bounded resources, no crash/reset/corruption, no secret/token echo or file/debug exposure; placeholder retains; no authentication/CSRF mechanism required |
| H2A-POWERLOSS-001 | Interrupt power before/during complete `submitted` write, pending-generation record, `active` commit and final `meta.commit_marker`; exercise generation wrap | Only matching complete active schema-4 generation boots or fail closed; stale/incomplete pending cannot become active; no mixed fields or silent old-secret import |
| H2A-CFG-FIELD-001 | Omit/invalidate each required logical field inside `appcfg`: `llm.base_url`, `llm.model_id`, `llm.authorization_value`, `llm.timeout_s` and independent STT/TTS fields; verify removed `llm.max_chars`/`tts.max_chars` fields are rejected as unknown | Named field error; no conversation loop or default/agent/chat identity; invalid timeout and a missing secret fail closed; logical names are not independent NVS keys |
| H2A-CFG-VERSION-001 | Exercise schema-4, schema-3/2/1, downgraded, unknown and corrupt `submitted`, `active` and `meta` generations, plus an explicit first-setup provisioning save against an incompatible-schema namespace | Version/length/integrity/generation/commit checks enforced; old/unknown configurations rejected at boot with **no migration**. Legacy `cfg.*`, `oc.*`, `.api_key` values/secrets are neither read nor migrated; an authorized provisioning save replaces an incompatible-schema namespace with fresh schema-4 generation 1, while corrupt current-schema data still fails closed |
| H2A-PORTAL-ASSET-001 | Block WAN and load AP and STA portal on recorded devices | All assets device-local; no CDN/font/script; sizes recorded |
| H2A-PORTAL-001 | After setup, read/write independent Wi-Fi/STT/TTS/direct-LLM values including host/model/timeout and separate Authorization controls; verify the portal has no `maxlength` on `#llm-system`/`#llm-input`/`#tts-input` and no character-cap fields; inspect diagnostics | Valid updates persist only in active `appcfg` generation; GET returns nonsecret configuration plus `stt/tts/llm.headers_configured` and `password_configured`, never `.authorization_value` or `headers_json`; no conversation ID/agent field exists |
| H2A-PORTAL-SEC-001 | Inspect GET/HTML/UI/errors and rejected malformed/out-of-bounds/replay/rapid POSTs; exercise every exact token-parser case below | Secret is write-only/replaceable and never represented masked or generated. Missing/`""` service input keeps prior secret; password `null` clears only Wi-Fi. No secret/Authorization/token in HTML/URLs/redirects/logs; robustness only, not auth/CSRF |
| H2A-MDNS-001 | Resolve/open same STA portal from a recorded phone and desktop; separately block mDNS | Stable documented mDNS name/port/address, usable HTTP portal; diagnostics/serial/status provide IP fallback while mDNS is blocked |
| H2A-MDNS-AP-001 | Required: put two configured devices with the same mDNS label on one STA LAN. Optional diagnostic: observe AP discovery without treating it as the STA portal | Required: hostname stable/documented, collision gets deterministic suffix and both stay reachable. Optional: AP service naming is not misrepresented as the active STA portal; it is not an AP-exit condition |
| H2A-NVS-REBOOT-001 | Controlled reboot/power cycle after valid setup | Wi-Fi and supported setting persistence exactly; no portal needed for reconnect; sanitized counters/hashes only |
| H2A-NO-FALLBACK-001 | Separately remove configured Wi-Fi, DNS/upstream reachability, auth/TLS trust, and reboot with valid config | Named runtime failure retries/reports; no provisioning AP; turn cannot start without STA; previous valid config retained |
| H2A-ROAM-LOSS-001 | Ten-minute Wi-Fi outage with initial STA backoff plus roam/outage/recovery | Exponential backoff attempts; AP remains down; recovery timings/association/next operation recorded |
| H2A-BOOT30-001 | Hold BOOT <30 s, around threshold and >=30 s; continue hold across deadline, then release | <30 s does nothing; >=30 s requests reset; reboot after release; both `appcfg` blobs/meta including Wi-Fi/provider/direct-LLM settings and secrets erased, and the `testcfg` test-record namespace erased via `nvs_erase_all` without touching `appcfg` or Wi-Fi NVS data; AP starts; no provider revocation implied |
| H2A-NO-REVOKE-001 | After BOOT30, operator performs separate provider-side check with controlled credential | Device erasure is not provider revocation; no credential in evidence |
| H2A-LED-001 | Exercise every required LED state and reset transition | Direct visual/video observation with serial/device timestamps, not serial alone as LED proof |

Automatic captive-portal launch varies by OS release, browser, connectivity checks, and network
policy. Report exact behaviour rather than promising universal automatic opening. The plain HTTP
portal must not auto-submit credentials to external origins.

`CFG-003` requires atomic generation/commit writes; `PRV-008` device-local assets; `CFG-004` treats
secrets as write-only with no masked or generated representations. No silent mock/default provider
selection or legacy secret migration is permitted (`CFG-001/002/005`). NVS remains unencrypted;
best-effort portal buffer clearing is not encryption.

### HOST-UNIT-PORTAL-CONFIG-001 — schema-4, URL and exact token parser (HOST-UNIT partial; device HIL NOT EXECUTED)

This **HOST-UNIT** test list is populated only from actual host build/test runs; the current host
coverage (`tools/host-test`, 10/10 tests PASS, unsanitized MinGW GCC 16.2.0 build with
`-DYKV_HOST_SANITIZERS=OFF`; MinGW configure reported
`Performing Test YKV_SANITIZER_RUNTIME_WORKS - Failed`, so no ASan/UBSan pass is claimed) exercises
the schema-4 parser, store mock, portal markup and protocol budgets; a mocked-fetch
headless-Chrome DOM check additionally passed 52/52 assertions (HOST-UNIT/DOM only). The
`test_llm_test_config` and `test_llm_test_store` targets additionally wrap
`malloc/calloc/realloc/free` with GNU ld `--wrap` and enforce a 110,592-byte live-byte ceiling for
18,606-character prompt apply/public/stored/request/prompt-parse and NVS save/load paths,
malformed/escaped/duplicate/NUL inputs, Authorization retention and TTS speed formatting
(HOST-UNIT software allocation-budget evidence only; not device heap headroom). Device
partial evidence from COM7 current review firmware (`yankivo.bin` `0xfb720` = 1,029,920 bytes,
sha256 `bd60797757577efa67bf3c279b63c3e2c97c3fd86ff693cb0c0115a243be06c5`, project version
`332c19f-dirty`; prior dedupe/first-setup images `014097b`/`0xfb6b0`, `0xfb6e0` and
`de04107-dirty`/`0xfba80` are historical): first-setup save to `corpse` on the earlier `0xfb6e0`
image produced schema-4 generation 1; boot logged `Verified Wi-Fi configuration generation 1;
STA-only boot` and `STA ready: 192.168.2.117`; current `GET /api/diagnostics` reported
`firmware_version:"332c19f-dirty"`, `generation:1`, `sta_connected:true`, `ap_active:false`,
`ip:"192.168.2.117"`, `join_state:"connected"`, `last_error:""`, `free_heap:162548-162856`,
`portal_asset_bytes:12962`; `GET /api/config` reported `schema:4`, `wifi_ready:true`,
`complete:false`, timeouts 30, no secrets; each test-config GET returned schema 1 with empty
endpoint/model, `language:"tr"`, `system_prompt:""`, `timeout_s:30`, `silence_ms:600`,
`headers:[]`, `extras:[]`, `configured:false`. Live COM7 POST/GET/update/DELETE test-config
checks for LLM/TTS/STT all returned 200 (HTTP `http://192.168.2.10:2099/v1` saved; trailing
slash returned 400 `invalid_base_url`; update applied `auto2`/45 s; DELETE cleared to
`configured:false`) with no reset or panic. The device `/` gzip body is 12,962 bytes (sha256
`29d37adf524057c0639ee7dc61523eec1bad313133b833acc0479bb5f1be32da`), decompressing byte-equal
to `portal.html` (49,988 bytes, sha256
`969a210a8720213556556880f67f485748f5b6c65e4349a8820caf9ec693cf81`) with zero `required`,
`novalidate` present, and no `id="insecure"`/`allow_insecure_http` markup. Live-device headless
Chrome passed 31/31 checks on the prior asset: `#save` before the single bottom `#stt-test`, each service's
settings inside its matching test panel and unique, one URL/model/timeout/Authorization label
and control per panel, one STT language, one TTS voice, default 0.6 s silence status text, no old
duplicate controls, no `id="services"`/`.service-settings` and no combined `Hizmet ayarları (STT,
LLM, TTS)` heading, and zero `maxlength`. Captive-prompt, full-service-save, reboot/factory-reset,
power-loss and mDNS-collision cases remain NOT EXECUTED / NOT MEASURED. The placeholders below
must not be read as passing physical measurements. Current heap-refactor image: `yankivo.bin`
`0xf67f0` (1,009,648 bytes, sha256
`90044bf85a4f257f231f9917d8d62f804ecbc32da9dc3ed1098a77b519eda6b0`, project version
`82e1703-dirty`), full-layout flashed over COM7. Live 2026-12-20 checks: 18,606-character UTF-8
prompt (Turkish text, quotes, backslash, newline, tab) saved `200 {"saved":true}`, GET returned
byte-equal content and `prompt_chars=18606`/`configured:true`/`timeout_s:120`, panel request
`{"input":"ping"}` returned `200 {"ok":true,"status":200,"response":"Pong."}`, embedded-NUL input
returned `400 {"error":"invalid_input","field":"input"}`, `P*18606` restored and requested 200,
and diagnostics showed `generation:1`, `sta_connected:true`, `free_heap:154332-163100`,
`portal_asset_bytes:12962` with no reset/panic. The earlier request `401`/`502` was an invalid
stored upstream token, not a request-path defect.

| Case group | Planned inputs and required outcome | Execution record |
|---|---|---|
| Exact valid Authorization object | Separately for `stt`, `tts`, `llm`: JSON object with exactly one `Authorization` string of ASCII 32..126 and at least one nonspace; retain complete string verbatim, including spaces within a nonempty value | PARTIAL - host `test_portal_config` validates the implemented full `Authorization: <value>` line parser (`authorization_header`, 10/10 ctest PASS); canonical `headers_json` object grammar is NOT implemented; live portal NOT EXECUTED |
| Duplicate and alternate members | Duplicate `Authorization`, case variants `authorization`/`AUTHORIZATION`, `X-API-Key`, `Cookie`, `X-Session`, two headers, nested object/array, numeric/bool/null values | Reject entire submitted service update without selection or token echo; never treat an alternate header as Authorization | PARTIAL — implemented schema-4 parser rejects duplicate/unknown members; historical test-record parser rejects duplicate header names case-insensitively but still accepts `Authorization` and other custom header names via direct API (portal UI rejects Authorization in custom rows); canonical `headers_json` grammar NOT EXECUTED |
| Secret characters and bounds | `""`, all spaces/tabs, ASCII 31/127, non-ASCII Unicode, CR, LF, CRLF, escaped control characters, overlength value, trailing/leading JSON junk | Reject; only visible ASCII 32..126 and >=1 nonspace is valid; no CR/LF/token leak in response | PARTIAL — host parser tests (`test_portal_config`, `test_llm_test_config`) cover implemented line/header bounds (384-byte value, 399-byte line) and control-character rejection; canonical `headers_json` object cases NOT EXECUTED |
| Retention and Wi-Fi clearing | Missing/omitted service field and exact `""` retain old service secret; nonempty invalid input never overwrites it; JSON `null` password clears Wi-Fi only; missing/empty password retains it; initial absent service secret fails closed | Required state transitions validated in parser/model test; no secret is included in fixtures/results | PARTIAL — host tests cover `appcfg` authorization retain and Wi-Fi password null/empty retain; test-record header empty-value retain covered; full live portal transition NOT EXECUTED |
| GET and UI separation | Three separate POST inputs, GET responses and rendered HTML for configured/unconfigured combinations and rejected writes | GET has `{service}.headers_configured` and `password_configured` only; never actual, masked, generated or re-presented secret, `.authorization_value` or input `headers_json`; no shared service auth UI | PARTIAL — `appcfg` GET has `headers_configured`/`password_configured` only and HTML/host checks show one dedicated Authorization control per panel with no shared service auth UI; test-record GET additionally returns header names, extras, voice, language, system prompt, timeout, silence and `configured`; live portal NOT EXECUTED |
| Base URL acceptance | `https://<service-host>/v1` template and reserved `https://configured-host.example/v1`, independently per service; valid DNS/IPv4, optional port | Accept exact absolute HTTPS `/v1` base only; construct only the specified three endpoint suffixes; no `/models` request | PARTIAL - host `test_portal_config`/`test_llm_test_config` accept HTTPS and HTTP `/v1`; live COM7 firmware accepts HTTP `http://192.168.2.10:2099/v1` for LLM/TTS/STT test records (supplement operator correction 2026-12-19); no live `/models` request observed; canonical HTTPS-only baseline retained as authority |
| Base URL rejection | HTTP/other schemes, missing/empty host, invalid DNS/IPv4/port, userinfo/embedded credentials, `/v1/`, additional path, query, fragment, whitespace/control/backslash and ambiguous encoded path | Reject before commit/networking; report field without secret details; no URL canonicalization into a prohibited alternate | PARTIAL - HTTP is accepted per 2026-12-19 operator correction; host tests and live COM7 reject trailing slash `/v1/` with `invalid_base_url`; malformed host/port, userinfo/query/fragment and other schemes covered by host parser tests; full live negative matrix NOT EXECUTED |
| Schema-4 fields | Presence/type/range of `llm.base_url`, `llm.model_id`, `llm.authorization_value`, `llm.timeout_s`; similar STT/TTS authorization fields; removed `llm.max_chars`/`tts.max_chars` rejected; no agent/conversation ID | Validate independent service values and required secret/model presence; no plaintext build default | HOST-UNIT PASS (`test_portal_config`, 10/10 ctest); SERIAL/NETWORK HIL NOT EXECUTED |
| Opaque blob generations | Only `appcfg` keys `submitted`, `active`, `meta`; schema marker=4; u32 generation equality, commit-marker-last, length/integrity, pending interruption, wrapped serial arithmetic | Recover last matching active or fail closed; never activate partial submitted data; submitted/active/meta consistency required | HOST-UNIT mock PASS (`test_config_store_esp`); SERIAL-HIL power-loss NOT EXECUTED |
| Unknown old data | schema 3/2/1, downgrade, unknown future schema, torn blob, legacy individual keys including retired `oc.*`; explicit first-setup save against incompatible-schema store; corrupt current-schema store | Boot rejects old/unknown data with **no migration** and no old gateway secret import; authorized provisioning replaces incompatible-schema namespace with fresh schema-4 generation 1; corrupt current-schema data still fails closed | HOST-UNIT mock PASS (`test_config_store_esp`: old-schema rejection/replacement, failed first-setup retry, corrupt schema-4 rejection). SERIAL-HIL PARTIAL (firmware `0xfb6e0`, COM7): schema-3 boot logged `No committed schema-4 configuration; opening setup AP` and `Incompatible appcfg schema; provisioning will replace it` at generation 0; after authorized `corpse` provisioning save, boot logged `Verified Wi-Fi configuration generation 1; STA-only boot`; HTTP `GET /api/diagnostics` returned `generation:1`, `sta_connected:true`, `ap_active:false`; `GET /api/config` returned `schema:4`, `wifi_ready:true`, `complete:false`, no secrets. Captive-prompt/full-save/BOOT30/power-loss/mDNS-collision and corrupt-storage physical tests NOT EXECUTED |
| RAM/NVS security posture | Portal temporary secret buffers and factory-reset behavior; artifact/log scan | Overwrite portal RAM copies as feasible; never claim NVS encryption, secure erasure of flash, auth or CSRF | NOT EXECUTED (physical reset remains NETWORK/SERIAL-HIL) |

The initial AP retry rule is `PRV-001(b)/007`. A failed post-setup write preserves the previous
valid configuration (`CFG-003`) and opens AP for retry (`PRV-001(b)`); those behaviours are not
mutually exclusive. Invalid write, interrupted write, failed join and ordinary runtime Wi-Fi loss
must be separately recorded. Runtime Wi-Fi loss uses backoff/no AP (`NET-003`). Excluding a failed
post-setup write from `PRV-001(b)` would narrow the baseline and requires approved change control.

`YKV-SEC-004` explicitly makes local portal authentication and CSRF protection out of scope, with
open unauthenticated HTTP an accepted risk. The security test must not require, claim, or reject
those behaviours as if they were functional requirements. Input/size/format checks, resource
robustness and no credential readback remain mandatory.

## 11. H2b: time, upstream TLS and secret-free logs

### H2B-SNTP-001 — time prerequisite

With synchronized time and a valid development trust anchor, complete a controlled upstream TLS
request as that fixture permits. Block SNTP on the recorded device and reboot. Every TLS request
must remain blocked until time is valid; a clear error is required and no unvalidated HTTP/TLS
fallback is allowed. Check that stopping a turn does not corrupt NVS, raise AP or leave the amp on.
Neither NTP server hostname nor actual uploaded credentials is recorded.

### H2B-TLS-001 — mandatory certificate validation for three upstreams

Use a real device client against authorized development PKI for controlled wrong, expired,
not-yet-valid, untrusted-CA/identity and interrupted TLS cases. Record sanitized provider label,
trust/certificate failure class, firmware artifact hash, heap/connection observation and absence of
bypass. Complete real-upstream TLS observations for STT, TTS and LLM during their H3/H4 tests
before closing production TLS verification. Local plain-HTTP mock paths are explicitly development
fixtures, never substitutes for `YKV-SEC-001`.

Record true sequential usage in the supplied `H2C-MEM-001` memory report, not merely successful
individual handshakes.

### H2B-LOG-SECRET-001 — live-turn log audit

With real NVS-supplied configuration and at least one live controlled STT/LLM/TTS turn, audit
all enabled log levels, serial, portal responses, generated metadata and retained artifacts. No
secret, raw transcript, response text, credentials, provider identity or URL may appear. Only
sanitized controls, status classes, sizes/timings/error IDs and approved nonsecret hashes remain.
Static scans and mock-only audits cannot close this H2b gate.

BOOT30 belongs to H2a, not H2b. Record its monotonic timing and behaviour there. For H2b's failures,
verify that no transient upstream error, ordinary reboot, Wi-Fi loss, or short BOOT press causes a
factory reset. After any local erasure, upstream credential revocation is a separate operation.

The live-turn log audit requires an existing controlled turn, so its execution follows direct-
provider readiness. A pre-H4 audit may cover the post-setup portal, a controlled STT operation,
and development downstream request/payload activities with sanitized fields. These activities build
into H3/H4 readiness; they do not claim a wake-to-speaker turn or real TTS/LLM acceptance.
Do not close H4 merely because that audit uses a development response path. Report exactly which
sources were live and which were development mocks.

## 12. H2c: product memory feasibility and separate development fixtures

### H2C-MEM-001 — memory report

Measure a real product ring with explicit byte allocation and placement. The 12 s target is 384,000 B
of 16 kHz mono s16le; a report may document reduced capacity rather than claim the target fits. Run
bounded continuous converted capture, portal/HTTP work, sequential STT/LLM/TTS requests and
TTS chunk playback through the representative product stages. Include selected wake-model arena
actual or argued pre-H3b estimate and its provenance, largest free block, minimum/lifetime heap,
buffer high-water, allocation failures, simultaneous external TLS count, peak playback heap and
reset/watchdog outcomes. Actual chunk size/placement is measured, not derived from a generated
sine or the isolated 38,400-byte H1 buffer.

Close only when achieved ring capacity/placement is measured, no externally connected TLS
sessions overlap, TTS chunks are consumed without whole-response buffering, a documented wake arena
estimate and heap floor are recorded. H2C-MEM-001 remains NOT EXECUTED in the H1-disposition
record. Development TTS/LLM clients and mocks may be used to exercise these paths before H4,
but their H4 direct-service and end-to-end acceptance remains open pending real-upstream evidence.
Model selection
and measured FAR/FRR stay in H3b; a later concrete wake arena can invalidate the H2c estimate and
requires re-review.

The following fixtures support the H3/H4 client requirements and H2b/H5 development faults; they do
not themselves close H2c. The real device must initiate every tested request. Development mocks
bind only to the test network. They are not deployed by Yankivo, auto-discovered defaults, or a
release fallback.

The H3b wake model/arena is measured on selection and H4 completes real LLM service/TTS evidence;
there are no 'H2c provider contract' gates in v1.5.



### DEV-STT-MOCK-001 (legacy H2C-STT-MOCK-001) — direct STT request shape

Verify a device-originated transcription request against OpenAI-compatible transcription semantics:

- the configured base URL/path is used and the request contains an actual audio upload;
- the body length is known and sent using **`Content-Length`**, not indefinite/chunked upload;
- filename, content bytes, and MIME are explicit, with WAV metadata matching the PCM sent;
- configured model is sourced from NVS, with no hardcoded real ID;
- `language` (default `tr`), `response_format=json`, `temperature=0`, and timeout/retry behaviour
  match the frozen H0 contract;
- JSON `text` parsing applies generic transcript hygiene (invalid UTF-8 bytes, controls and
  invisible format characters dropped; whitespace collapsed and ends trimmed; printable content
  preserved) without speech-provider rewriting; tests cover empty, control-only, invalid-byte,
  printable-Unicode and buffer-bound results;
- a shorter-than-two-character or punctuation-only transcript quietly ends the turn with status
  and causes **zero** LLM/TTS requests;
- mock `language` rejection produces an explicit configuration/compatibility error; the field is
  never silently dropped;
- a body exceeding `stt.max_upload_bytes` is rejected locally without a network request;
- implementation notes identify the chosen non-chunked streaming or single-bounded-body mode and
  why the server is not assumed to support streaming.

Capture only method, route template, status, sizes, timing, and redacted header names. Test bounds,
interrupted upload, bad status, malformed JSON, missing text, and delayed responses. These are
`DEV-MOCK-HIL`, not real STT results. They satisfy only the mock-specific acceptance rows after
actual execution.

### DEV-LLM-MOCK-001 (renamed retired gateway test; see retired H2C-GW-MOCK-001) — direct LLM

**PLANNED / NOT EXECUTED. The rename is not a test pass and produced no evidence.** The old gateway
semantics are retired; this test has no agent, conversation ID, gateway session header or history.
The device must call exactly `{llm.base_url}/chat/completions`, never `/models` or a management route.
OpenAI SDK compatibility describes this HTTP envelope only: no SDK runtime is required.

Verify:

- Base URL was validated per `HOST-UNIT-PORTAL-CONFIG-001`, the host is independent of STT/TTS and
  no intermediate/custom gateway is present. The only upstream `Authorization` header uses the exact
  retained `llm.authorization_value`, never a bare/normalized/re-prefixed secret and never another
  service's secret or custom auth/session header. Evidence contains sanitized header names and an
  approved comparison result only, never the actual value.
- Request is bounded UTF-8 JSON with `model` = `llm.model_id`, optional leading
  `{"role":"system","content":<saved system_prompt>}` (omitted when empty), exactly one
  `{"role":"user","content":<current transcript>}` and `stream:false`. No default model, agent/chat
  identity, assistant/tool/history message, audio, STT/TTS configuration, identity, hostname or
  secret is forwarded. There is no fixed transcript character limit: buffers are sized dynamically
  from the actual content plus the JSON envelope (`ykv_json_llm_request_size`), and local requests
  that do not fit the heap allocation budget fail without truncation. System prompt persistence is
  bounded only by the 24 KiB `llmtest` JSON/NVS budget (`nvs`/`testcfg`) and prompt/config POST bodies by 24 KiB. Preserve
  ordinary UTF-8 and escape only required control/quote/backslash characters. `llm.timeout_s` covers
  the whole request.
- Complete response body is capped at 16,384 B (`YKV_HTTP_RESPONSE_MAX`) including over-declared
  Content-Length or cumulative chunked bytes. Parser buffers are bounded by that response body and
  heap budget, not a fixed answer character cap. Chunked HTTP framing may be bounded, but
  SSE/data-event streaming is rejected.
- Response Content-Type is valid JSON (`application/json` with optional parameters or valid `+json`);
  wrong/missing text/HTML Content-Type rejects even with a plausible body. Complete bounded JSON has
  a top-level object and exactly one `choices` element, whose object `message.content` is a nonempty
  JSON **string**. There is no fixed answer character limit (`llm.max_chars` is removed); accepted
  content is bounded by the 16,384 B response-body cap and dynamic heap buffers, without converting
  this into a measured RAM claim.
- Empty/missing/content wrong shape or type (null, array, object, number/bool), string choices or
  message, empty/all-whitespace content, multiple/empty `choices`, trailing second JSON, invalid UTF-8,
  malformed escapes, duplicate ambiguous parser members, over-cap content and oversize response all
  reject. Unknown safe metadata may be ignored, but no inferred answer is generated.
- Premature EOF, declared-length mismatch, missing closing delimiters, partial content, mid-UTF-8 or
  escape truncation, server disconnect and a concatenated follow-up body reject. An oversized/truncated
  valid-looking prefix is never offered to TTS: truncation is not successful parse acceptance.
- No `tools`, tool choice, function call, tool execution or tool message is requested; `tool_calls`,
  function/tool reply messages, tool finish reasons and tool JSON as answer content are rejected, not
  treated as text. Finish reason length/incomplete content rejects. No remote tool/memory context exists.
- 4xx/429/5xx, timeout, TLS failure, wrong host and disconnect map to `YKV-E-LLM-*`: safe idle/error,
  no reboot, partial TTS or amplifier enable, then a fresh turn works. Cancellation closes the current
  socket and sends no second cancellation or replacement request.
- Consecutive requests each contain only their own transcript. The device does not send or assume
  conversation ID, history, gateway session or remote context. `H4-LLM-STATELESS-001` owns that audit.

Capture method, route template, status classes, size/timing and sanitized header names only. A mock
cannot prove real provider credentials or certificate compatibility. All such tests remain
`DEV-MOCK-HIL`, not REAL-UPSTREAM acceptance.

### HOST-UNIT-LLM-PARSER-001 — LLM serializer/parser planned cases

**PLANNED / NOT EXECUTED; no host-unit result exists.** These host cases complement the device mock;
they can prove parser logic only, never hardware, runtime integration, memory headroom or provider
compatibility. Parent-session implementation/test work may populate the record after an actual build.

| Case group | Planned input and required outcome | Pending result |
|---|---|---|
| Frozen request shape | Optional saved system prompt as leading system message, current transcript in exactly one user message; configured model and stream=false only | Exact fields/types/UTF-8 escaping; reject history, agent, conversation/session/tools and foreign configuration; no `/models` | HOST-UNIT PASS (request-body order/system/empty cases) |
| Request bounds | Dynamic request sizing from transcript/system prompt/model including multibyte/required-escape cases; model 64 ASCII bytes max; no fixed character cap; prompt POST body 24 KiB and record 24 KiB budgets; allocation-budget ceiling 110,592 bytes with allocation-free writers/in-place parse | Reject allocation/body overflow without network or pretending truncated JSON is valid; preserve ordinary UTF-8/escape required characters; exact buffer size includes NUL | HOST-UNIT PASS (`test_product_protocol`, `test_llm_test_config`, `test_llm_test_store`; 18,606-character prompt included; GNU ld `--wrap` allocation-budget tests under 110,592 bytes) |
| Response content type/string success | Valid application/json or +json complete one-choice response with nonempty `message.content` string of 1/ordinary/long uncapped values | Accept only after full parse; trim only per documented downstream handling, not schema confusion | HOST-UNIT PASS (uncapped extraction/validation); device mock NOT EXECUTED |
| Response shape rejection | Wrong Content-Type, `choices:[]`, multiple choices, wrong top-level/choices/message/content types, null/missing/empty/whitespace content, over 16,384 B response cap | Reject whole response; no text to TTS; no truncation into success | HOST-UNIT PASS (shape/UTF-8 validation); device mock NOT EXECUTED |
| Streaming/truncation/size | SSE, partial JSON, early EOF, bad Content-Length/chunked end, boundary 16,384 B and +1, incomplete UTF-8/escape, oversized tool/metadata prefix | Reject mechanically within the dynamic/heap budget and 16,384 B response cap; never confuse accepted JSON parse with complete valid response | HOST-UNIT transport/bounds PASS; device mock NOT EXECUTED |
| Tool replies | `tool_calls`, function/tool messages, tool finish reason and tool-JSON-as-text fixtures | Reject; no request or execution of tools and no TTS answer; no legacy text-or-reject option | NOT EXECUTED |
| Error/cancel/statelessness | Connect/read/overall timeouts, status errors, TLS/disconnect, cancel after partial receipt and two different turns | `YKV-E-LLM-HTTP/TIMEOUT/RESPONSE` mapping; close existing socket/no second request; next works; only current transcript persists transiently | NOT EXECUTED |

### H4-LLM-STATELESS-001 — renamed, planned stateless development and final audit

**Not executed; superseded H4-OC-HISTORY-001 supplies no pass.** Before H4, inspect application config
and current-turn allocations plus sanitized consecutive development requests. Only nonsecret `llm.*`
runtime settings and current-turn buffers may exist; no transcript/answer/request history, conversation
ID, agent, remote-memory/session identifier or accumulated messages persist across turns. Overwrite
transient buffer content when no longer needed as feasible, without claiming persistence proof from
deletion alone. Repeat under actual H4 direct-LLM operation to close `YKV-LLM008`. Compare second body
for current-only user content and verify no service-side context dependence. This test never tests or
restarts the retired OpenClaw integration.

### DEV-TTS-MOCK-001 (legacy H2C-TTS-MOCK-001) — WAV handling and playback error paths

Verify request JSON fields `model`, `voice`, `input`, `response_format=wav`, `speed`, with NVS-only
model/voice. Verify there is no fixed `tts.max_chars` cap: input is split at sentence/word
boundaries into ~180-scalar provider pieces with no piece-count cap and complete concatenated
playback (no truncation). Verify over-body/over-heap inputs are rejected without truncation.
Return development WAV variants: canonical PCM WAV, extra chunks, odd-byte padding, 16/24/48 kHz
inputs, other channel counts, truncated `data`, inconsistent sizes, non-audio/compressed body, and
oversized/chunked response if supported. Validate `fmt `/`data` chunks safely, bound allocations,
never trust WAV length beyond received bytes, and reject invalid/non-WAV input before playback.
Measure bounded resampling/consumption as a development fixture in `H2C-MEM-001`.

A mock-generated WAV that reaches the real speaker may prove firmware playback under a controlled
upstream (`DEV-MOCK-HIL` plus `ACOUSTIC`), but it is not evidence of successful real TTS service.
Real pitch/duration and amplifier acceptance remains H4-TTS-SPEAKER-002.

### DEV-TLS-001 (legacy H2C-TLS-001) — real-device development TLS fixtures

Test trusted development PKI, untrusted CA, expired/not-yet-valid certificate where controllable,
wrong hostname, handshake interruption, slow handshake, server disconnect, and certificate/time
unavailability. These observations feed `H2B-TLS-001`; the negative development fixture must fail
closed and is not proof of real-upstream certificate acceptance. Plain-HTTP mock paths are labelled
development fixtures only and never satisfy `YKV-SEC-001` certificate validation or `YKV-SEC-002`
time prerequisite for upstream traffic.

Feed heap observations from handshakes and sequential STT -> LLM service -> TTS operations into
`H2C-MEM-001`. The limit is three maximum external TLS sessions, used sequentially, never
concurrently. Record actual connection reuse/closing policy, absence of overlap, timeouts, minimum
heap, largest block, allocation failures and repeated-handshake trends.

### Pre-H4 readiness

The v1.5 milestones require network/TLS/memory readiness before H4, while direct TTS and
LLM acceptance belongs to H4. Laying groundwork for those gates with authorized development
endpoints is supporting execution preparation, not a reassignment of H3b, H3, or H4 requirements.
The H2b live log review and H2c representative-memory work close their own gate observations;
real STT remains H3, and real TTS/LLM/service-chain/physical playback remain H4.

## 13. H3: direct STT and quality

### Legacy aliases

Existing records may use these aliases only for indexing; legacy prefixes do not assign phases:

| Legacy ID | Authoritative ID / disposition |
| --- | --- |
| H2B-MDNS-001 | H2A-MDNS-001 |
| H2B-MDNS-AP | H2A-MDNS-AP-001 |
| H2B-PORTAL-001 | H2A-PORTAL-001 |
| H2B-PORTAL-SEC | H2A-PORTAL-SEC-001 |
| H2B-NVS-REBOOT | H2A-NVS-REBOOT-001 |
| H2B-NO-FALLBACK | H2A-NO-FALLBACK-001 |
| H2B-ROAM-LOSS | H2A-ROAM-LOSS-001 |
| H2B-BOOT30 | H2A-BOOT30-001 |
| H2B-NO-REVOKE | H2A-NO-REVOKE-001 |
| H2B-LED-001 | H2A-LED-001 |
| H2A-POWERLOSS | H2A-POWERLOSS-001 |
| H2C-STT-MOCK-001 | DEV-STT-MOCK-001 (outside the H2c gate) |
| H2C-GW-MOCK-001 | Retired contractual-history label only. New `DEV-LLM-MOCK-001` is NOT EXECUTED; no old test pass aliases to it (outside H2c) |
| H2C-TTS-MOCK-001 | DEV-TTS-MOCK-001 (outside the H2c gate) |
| H2C-TLS-001 | DEV-TLS-001 (fixture); closure uses H2B-TLS-001 + real-upstream evidence |
| H3-GW-REAL | Retired indexing alias only: new `H4-LLM-REAL-001` is blocked and not an old pass |
| DEV-GW-MOCK-001 | Retired planned test name: new `DEV-LLM-MOCK-001`, not executed |
| H4-GW-REAL-001 | Retired planned test name: new `H4-LLM-REAL-001`, blocked |
| H4-OC-HISTORY-001 | Retired planned test name: new `H4-LLM-STATELESS-001`, not executed |
| H3-TTS-REAL | H4-TTS-REAL-001 |
| H3-TTS-SPEAKER-002 | H4-TTS-SPEAKER-002 |
| H3-CONTRACT-CHAIN | H4-CONTRACT-CHAIN |

At the original H1/H3 snapshot no actual STT/TTS/LLM settings were available and real execution was
blocked. This is no longer the product state: the operator supplied the settings through the portal
and completed real upstream and physical acceptance. Never copy real values to the host or put
provider/model/voice IDs, endpoint hostnames, account names or Authorization values in artifacts.
Use sanitized labels and fingerprints for correlation. The table below remains the retained
procedure, not an instruction to repeat already accepted product integration.

| Test | Real-device action | Evidence and limits |
| --- | --- | --- |
| H3-STT-REAL-001 | Send known non-personal utterance WAV directly to `{stt.base_url}/audio/transcriptions`, using the bounded non-chunked/device body chosen and documented from `DEV-STT-MOCK-001` | Request observed at configured HTTPS host with no Yankivo intermediary, correct multipart/file/type/Content-Length/WAV fields, NVS-only model, body cap enforced, status/byte/timing metadata, sanitized transcription result or redacted outcome |
| H3-STT-ERRORS-002 | Exercise H3 error taxonomy under authorized STT and explicitly labelled DEV mocks | `YKV-E-STT-HTTP-4XX` no retry/specific class; 429 bounded backoff; 5xx limited attempts; timeout abort socket; missing/empty text quiet termination; field rejection config/compatibility error. Record natural real results separately from injected mock results; no fabricated statuses |

Direct LLM, TTS, physical TTS speaker and full-chain real-service checks are deferred to
section 15 under the v1.5 H4 phase. Legacy `H3-LLM-REAL`, `H3-TTS-REAL`, `H3-TTS-SPEAKER` and
`H3-CONTRACT-CHAIN` IDs map there as shown in the alias table.

Do not deliberately attack or exhaust real providers. Malformed responses, 429, 5xx, timeouts and
disconnects are primarily injected with development mocks in section 12. Naturally occurring real
errors may be reported as `REAL-UPSTREAM`; fabricated status descriptions are forbidden.

For STT quality evaluation, use the approved scripted Turkish corpus of 20 clean and 10 noisy
sentences, reference transcripts, normalization policy, and S/D/I/WER calculations. Separately label
digitally mixed noise vs actual room/host-speaker acoustic noise. Record provider/configuration only
by sanitized labels. Corpus size and bootstrap uncertainty must accompany WER; 20 sentences cannot
resolve very small percentage differences. This plan supplies no measured WER, noisy WER,
early-truncation, missing-segment, or quality result.

### H3 exit — STT only

Real STT needs a successful actual device-direct request/result, correct multipart/WAV fields and
Content-Length, every listed empty/compatibility/HTTP/timeout/oversize error path, and the WER
table. A mock can fulfil only its stated field/error requirement, not the real-service acceptance.
H3-LLM-REAL, H3-TTS-REAL, H3-TTS-SPEAKER and H3-CONTRACT-CHAIN are legacy names for H4
evidence retained by traceability aliases, not H3 real-provider closure. All memory observations
remain attached to their actual run.

## 14. H3b: ready English wake model (historical procedure; selection now implemented)

The implemented selection is pre-trained **ESP-SR WakeNet10 `wn10_alexa`, “Alexa”** (historical WakeNet9s `wn9s_hijason`, “Hi, Jason”), not
microWakeWord. It is packaged from locked `espressif/esp-sr` 2.6.2 in firmware. The end user has
physically exercised detection, listening, STT forwarding and the full accepted response chain.
No model training occurred. The original licencing/third-party notice bookkeeping and FAR/FRR
fields below are not fabricated by the functional acceptance.

### H3B-NOTICE-001 — selected model and third-party notice

Record the selected model file, exact wake phrase, source URL, licence, artifact hash, reproducible
build provenance, and 16 kHz / 10 ms framing compatible with capture. Add model name, source URL and
licence to the repository third-party notices per `YKV-WAKE-001`–`004`; no custom Turkish training
or fine-tuning is allowed. The original unselected/no-notice notes were superseded: current
selection and [third-party notices](../THIRD_PARTY_NOTICES.md) are recorded. Physical H3b behavior
is accepted; FAR/FRR numbers are still only actual measured values, never fabricated.

`H3B-WAKE-001` uses the actual host speaker and actual device microphones at recorded positions and
levels. Run the approved English wake phrase from different voices/renderings, distances and room
noise; run phonetically similar phrases, ordinary English speech, media audio, silence, and TTS-like
audio as non-wake stimuli.

Per run record attempts, correct detections, missed detections, false activations, detection latency,
recording state entry, heap, and whether any upstream call started. Establish the acceptance sample
size and FAR/FRR/latency thresholds before judging results. Until then all metrics are
`NOT MEASURED`. Leaving the microphone continuously streaming to improve apparent wake performance
is not a pass. TTS playback must not accidentally retrigger the device.

## 15. OTA, embedded WakeNet model and 4 MB layout (2026-12-28)

Host coverage: `test_ota_support` (content-type and slot-size validation, state names, status JSON),
`test_llm_test_store` (`testcfg` save/load/clear, 18,606-character prompt round-trip, oversized
rejection preserving the committed record, `erase_all()` failure, `appcfg` isolation, factory-reset
order, reuse) and `test_provisioning` (OTA fieldset at the bottom outside `#settings`, file/upload/
progress/status ids, `/api/ota` XHR path, no external assets, diagnostics OTA fields). Full host
suite 12/12 PASS and `design_audio_dsp.py --check` PASS.

Device evidence (COM7, 4 MB flash, 2026-12-28): full layout flash
(`erase_flash`; bootloader `0x1000`, partition table `0x8000`, `otadata` `0x29000`, app `0x30000`,
`--flash_size 4MB`) with `yankivo.bin` 1,113,296 B (SHA-256
`E30824A979D2449CB908908B817D614FBB286B03C927F00D262B94F7BEF8647C`); first boot opened the setup AP
with empty NVS, the pre-migration plaintext backup was restored by the operator, and the device
joined the configured `corpse` network (generation 3, `complete:false`, Wi-Fi-only staged appcfg,
`llmtest` 18,277-character system prompt, `ttstest`, `stttest` intact). OTA error paths rejected
wrong content type (415), empty body (411), oversized image (413), non-image bytes (400, passive
slot aborted, running slot/config unchanged) and an early connection close. Real OTA uploads
switched `ota_0 -> ota_1 -> ota_0 -> ota_1` with `state:"valid"`, `pending_verify:false`,
`rollback_possible:true` after the first switch, and identical config/test records after each
restart. Historical WakeNet9s boot logs after OTA show `WakeNet Hi, Jason model validated in embedded srmodels (direct
WakeNet, no AFE); bytes=125947`, `OTA image confirmed valid; slot=ota_1 result=0`, and
`WakeNet Hi, Jason direct model ready; runtime chunk=512 samples mono rate=16000` with (current WakeNet10 log: `WakeNet Alexa model validated in embedded srmodels (direct WakeNet, no AFE); bytes=757473`, `WakeNet Alexa direct model ready; runtime chunk=...`).
`free=123224 largest=110592`. Limits: OTA is unauthenticated trusted-LAN HTTP; signed
firmware/secure boot, rollback of a deliberately corrupted startup image, and a physical
microphone/LLM/TTS turn after OTA were not asserted by this run. No secret values are recorded.

## 15. H4: direct LLM, TTS and actual acoustic end-to-end

These were initially planned tests, all blocked or unexecuted because runtime and provider settings
were unavailable at that baseline date. They are now completed in product/physical acceptance as
declared by the end user on 2026-12-25. The individual original case descriptions below remain
procedure labels; their absence of a numerical result in this document is not a current product
backlog or evidence that the accepted flow fails.

### H4 direct TTS and stateless LLM contracts

| Test | Real-device action | Evidence and limits |
| --- | --- | --- |
| H4-LLM-REAL-001 | **Current: ACCEPTED physical OpenClaw channel (2026-12-25); originally BLOCKED at baseline.** Uses configured `/chat/completions`, retained Authorization, model/system/current-user fields and stream=false. Test-record extras support OpenClaw top-level `user`; no Yankivo backend or `/models` call. | Physical working-flow acceptance plus sanitized existing HTTP 200 observations; no secret values. The old blocked label is historical, not a newly attributed `YKV-OC-*` pass. |
| H4-TTS-REAL-001 | Send deterministic non-personal text directly to real TTS with NVS model/voice, `response_format=wav` and configured speed | Actual bounded WAV/format/timing metadata; long-input policy, non-WAV/malformed/truncated failures validated by labelled DEV mock; model/voice only from NVS |
| H4-TTS-SPEAKER-002 | Play returned TTS WAV at 16, 24 and 48 kHz through bounded decoding/chunks and physical speaker | Correct pitch/duration, measured peak heap and independent host-microphone capture; start TX, 5–10 ms, enable, PCM, disable, stop TX visible in logs; amplifier low on every failure |
| H4-CONTRACT-CHAIN | Execute actual device STT -> direct LLM -> TTS in sequence | Every device stage starts from the previous response; no host relay/backend; no portal required; no upstream identity in evidence. Resource/connection trace proves no overlapping external TLS sessions (`YKV-TTS-009` H4 aspect), complementing `H2C-MEM-001` |

For direct-LLM tool-related/message or reply cases, rejection is mandatory: tool JSON is never an
answer, no tool is requested/executed, and none is forwarded to TTS. Wrong Content-Type JSON, wrong
shapes, empty choices, bounded non-JSON/oversize/streaming, truncated content and rate/timeout/HTTP
errors return to a safe state. Cancellation closes the existing socket and sends no second HTTP
cancellation request. Verify no transcript/answer/request history persists in NVS/RAM beyond the
current operation and that later requests never assume remote context.

### H4-E2E-PLAYBACK-001 — microphone isolation, wake lockout and recovery

Run 20 consecutive playbacks with the microphone stopped for the entire response playback. Record
capture-stop/start, processing and playback state logs plus independent host acoustic capture. No
self-trigger is allowed (`YKV-AUD-008`) and wake remains disabled during both playback and
processing (`YKV-WAKE-006`). A disconnected idle device never sends a provider request (`NET-005`).
End with a verified safe idle/reusable device; logs alone do not prove physical output.

### H4 end-to-end timing and recovery

`H4-E2E-001` must execute with the device, actual host acoustic stimulus, actual three upstreams,
and actual speaker output. No host relay, backend, Protocol A, or mock is permitted.

Capture these events in one correlation ID without logging secrets:

```text
t0 acoustic wake/command reference
t1 device wake detection
t2 recording start
t3 device VAD/end-of-command decision
t4 STT request start
t5 STT response complete
t6 direct LLM request start
t7 direct LLM non-streaming response complete
t8 TTS request start
t9 complete/bounded TTS WAV available (according to frozen design)
t10 first device playback buffer / amplifier-enable request
t11 acoustic playback onset observed by host microphone
t12 playback complete and amplifier-disable request
```

`H4-E2E-LAT-002` reports individual stages and t0-to-t11/t3-to-t11 distributions over a defined run
count. Use device monotonic time within a run and independently timestamped host acoustic traces.
Where host/device clocks are not synchronized, state the alignment method and uncertainty instead
of subtracting unrelated epoch timestamps. All P50/P95 fields are initially `NOT MEASURED`.

`H4-E2E-NEG-003` covers invalid/empty STT result, upstream rejection, LLM service empty response, TTS
invalid WAV, playback error, network loss at each boundary, and retry repetition. Development mocks
can create controlled faults but remain `DEV-MOCK-HIL`. Real network/disconnect cases are actual
hardware/network evidence. Following an error, the device must stop or safely bound the current
turn, request amplifier disable, show the defined LED state, preserve configuration, avoid AP
fallback, and permit a subsequent new turn when prerequisites recover.

`H4-E2E-WATCHDOG-001` separately induces an authorized network wait/playback hang and records hang
detection, abort/idle recovery, stopped audio, amplifier-disable request, NVS preservation, and next
new turn. The earlier H1 tone watchdog is a failed observation, never this H4 acceptance result.
All `YKV-E-*` conditions and `YKV-SYS-001` states are indexed in the report and observed through
`H4-E2E-001`/`H4-E2E-NEG-003` or this named fault test before `YKV-SYS-003`/`004` can pass.

Record early truncation and missing audio using actual speech reference, actual device capture,
sequence/length metadata, and upstream outcome. Do not infer acoustic word loss solely from a parser
result. With only 20 sentences, sentence-level truncation has 5% resolution; any stricter claim
requires a larger approved corpus or a clearly reported zero-observed limitation.

## 16. H5: recovery, memory, TLS, and soak

### H5-SOAK-001 — one-hour actual operation

Run repeated actual wake/turn cycles with real upstreams for at least one hour, while recording:
turn count, success/failure by sanitized class, unexpected disconnects, retry/reconnect counts,
unexpected resets, watchdogs, allocation failures, latency series, minimum/lifetime heap, largest
free block, audio-buffer high-water marks, TLS handshake/reuse counts, and portal/NVS health.

Do not redefine an intentional development reconnect as zero failures or silently exclude a failed
turn. Record environmental/upstream outages separately but retain them in the timeline. The plan
has no soak result and no claim of zero disconnects.

### H5-RECOVERY-002 and H5-TLS-MEM-003 — faults and trends

Exercise router power loss/recovery, Wi-Fi roaming, DNS failure, unreachable route, upstream connect
and read timeouts, TLS trust/hostname/time failures using authorized development infrastructure,
unexpected disconnect, repeated response errors, device reboot at safe points, and repeated
portal-read operations. Controlled HTTP failures may use development mocks but must be labelled
accordingly.

For every case record failure detection, retry/backoff, recovery time if recovered, next-turn
outcome, NVS preservation, amplifier error state, LED, and whether AP remained disabled. Recovery
never means factory reset, secret deletion, insecure HTTP fallback, disabled TLS validation, or
unbounded repeated connections.

After repeated TLS handshakes and turns, compare heap/largest-block/file-or-connection-count trends
with H0 budgets and H2c baselines. No leak, peak-RAM, or maximum-response stability conclusion is
made until those measurements exist.

## 17. Security and negative acceptance rules

1. Repository and log scans must find no real upstream base URL, real provider/account/model/voice
   identifier, Wi-Fi or portal credential, API key, Authorization/Cookie value, private key, or full
   NVS contents. A placeholder is not a credential.
2. Responses from portal read APIs and rendered pages must never return actual, masked, generated or
   re-presented secrets; configured-state booleans are not secret representations. Return only
   `{service}.headers_configured` and `password_configured`. Avoid secrets in query strings/browser history.
3. TLS identity failures stop that upstream call; no silent HTTP fallback, trust-all mode, or hidden
   retry flood is accepted. Development-only exceptions never satisfy real-upstream TLS evidence.
4. Invalid configuration or a failed save cannot silently select a mock/default real provider.
5. With a valid configuration, runtime Wi-Fi/upstream/auth/TLS failure does not reopen AP; BOOT30 is
   the provisioning re-entry path. A failed initial provisioning join retains/reopens AP for retry.
   A post-setup failed write preserves the previous valid config and opens AP retry under
   `PRV-001(b)`, without partially applying or erasing the config; see sections 2 and 10.
6. BOOT30 clears local secrets/settings but does not claim provider-side revocation.
7. Invalid upstream data, malformed portal requests, and resource-pressure tests must not produce a
   false ready/playback state, yet must avoid turning accepted open-AP/plain-HTTP risks into an
   impersonated security guarantee.
8. NVS/flash encryption is not required or claimed. The accepted risks of physical extraction,
   portal sniffing and the lack of automatic provider revocation remain documented, not mitigated.
9. Portal authentication and CSRF protection are explicitly out of scope under `YKV-SEC-004`.
   Neither is required, tested as an acceptance criterion, or claimed as protection. Secret
   readback prevention, bounded input handling and robustness remain in scope.

## Wi-Fi-only staged save fix (2026-12-28)

Reported (COM7, image `7befbd8-dirty` / v19): changing an existing Wi-Fi configuration by typing
SSID `unknown` and an invalid test password (or selecting it after `Ağları Tara`) failed with
`Kaydedilmedi; önceki ayarlar korunuyor: config: incomplete`. Root cause: the device `appcfg` was
still the Wi-Fi-only first-setup stage (`complete:false`, service fields default; real provider
values lived only in `llmtest`/`ttstest`/`stttest`), while the portal set `fullMode=true` once
`wifi_ready && connected` and posted the full form (empty services) to `POST /api/config`, which
strictly rejects incomplete service groups.

- Fix: `servicesReadyForAppcfg()` checks only `appcfg` service readiness (URLs, model IDs, voice,
  and either a typed Authorization line or `headers_configured`); test-record values/checkboxes
  do not count. Main `#save` uses `/api/config` only when `fullMode && (appcfg.complete ||
  servicesReadyForAppcfg())`; otherwise it posts `{wifi}` to `/api/wifi`. The backend contracts are
  unchanged: `POST /api/wifi` remains the strict Wi-Fi-only merge (saves staged or complete,
  retains empty password, `null` clears) and `POST /api/config` still requires a complete
  schema-4 record. Staged Wi-Fi-only saves report `Wi‑Fi kaydedildi` and the pending service
  completion; a full completion save clears the Authorization inputs as before.
- Host: `test_portal_config` adds `test_wifi_update_preserves_stage_and_complete` (staged
  `unknown` / redacted test password save stays `complete=false` with default service fields; complete appcfg
  Wi-Fi-only update keeps services/secrets and `complete=true`); `test_provisioning` asserts the
  portal routes staged Wi-Fi-only saves to `/api/wifi` and retains the full-completion route.
  Host `ctest` 11/11 PASS (unsanitized MinGW GCC 16.2.0); `design_audio_dsp.py --check` PASS.
- Build/flash: fresh ESP-IDF v5.4.1 `-Werror` image `yankivo.bin` 979712 B, SHA-256
  `CB3B4A4870F1919C8F108CEF5C9FA70E153CB9AE333873BCA6F5AAB55EE68140`, flashed over COM7
  (`flash-v19.log`); diagnostics `portal_asset_bytes:14281`, embedded portal matches source
  (`SHA-256 bcc9e87f773ad8555764741c2bf918d4edff7b68dcd7003cb65736c164266666`).
- Live physical evidence (COM7 + headless Chrome CDP on the device portal, `http://192.168.2.116`):
  staged `complete:false` portal with pre-filled test-record values and empty Authorization
  fields is `servicesReady:false`; typing `unknown` / redacted test password posts only
  `{"wifi":{"ssid":"unknown",...,"password":"<redacted>"}}` to `/api/wifi` and reports
  `Wi‑Fi kaydedildi, nesil 5`; selecting a scanned secure network likewise posts only `{wifi}`
  to `/api/wifi`; filling all service fields and Authorization switches to `/api/config` with
  `{wifi,stt,llm,tts}`; a complete appcfg keeps `/api/config` even with cleared inputs. Physical
  `POST /api/wifi` with `unknown` / redacted test password returned `200 {"saved":true,"generation":5,
  "wifi_ready":true,"complete":false}`; boot logged `Unverified Wi-Fi configuration; APSTA
  validation starts`, `Setup AP ready`, `config generation: 5`, `STA down reason=201
  (ap_not_found, join); retry scheduled, AP kept open` (network `unknown` was not present for the
  device at that moment, join did not succeed). After the failed `unknown` join, the operator connected to `yankivo-setup`,
  saved the original `corpse` credentials through the fixed portal Wi-Fi-only path and confirmed
  the device joined `corpse`; device is `generation:6`, `sta_connected:true`, `ap_active:false`,
  `last_error:""`, `ssid:"corpse"`, `complete:false`; service test records were retained.
- Limits: `unknown` join success was not observed on the device because the AP was unavailable at
  that moment; the operator connected to `yankivo-setup`, saved `corpse` through the fixed portal
  and confirmed the device joined `corpse`. Full-service appcfg completion after the fix was
  browser-intercepted only, not physically published; no secret or password value is recorded in
  this repository.

## 18. Reporting and exit review

A gate review indexes exact artifacts by requirement and test ID. Each requirement must show one
of `NOT EXECUTED`, `BLOCKED`, `FAIL`, `PARTIAL` for a named subcheck, `PASS`, or `ACCEPTED RISK`
with a reason; no category erases a failed functional test. Measured values come from recorded
artifacts only; the H1 qualified results are the specific exception to all-unexecuted initial
dispositions.

A review must reject evidence that:

- was generated purely on the host but labelled as device hardware evidence;
- lacks a real audio file for a required acoustic claim;
- lacks raw origin/sequence/integrity details for a claimed raw capture;
- substitutes a serial log for electrical GPIO or resistance measurement;
- uses a development mock to claim a real-provider contract pass;
- claims universal captive portal/mDNS behaviour from one client;
- contains secrets or real provider identifiers; or
- asserts channel mapping, bit alignment, anti-alias performance, memory headroom, WER, latency,
  wake performance, or recovery before it is measured.

- presents an ESP-IDF failure value, artifact hash, GPIO readback, DMA/write/event counter as
  audible/physical audio, or requires an electrical value despite the `YKV-HW-007` waiver.

### 18.1 Preserved initial-report limitations

At the original report, measurements other than the qualified H1 observations were unmeasured and
H1 was FAIL/open. The sixteen raw captures preserve a ten-block serial-integrity subcheck, not
physical microphone mapping/alignment/intelligibility. The separately authorized image pair
preserves clean explicit-write and bounded acoustic software-assisted subchecks (307/307 writes,
zero active queue events, measured 2.9 s enabled/zero disabled host windows); the historical
full-write failures are not deleted or converted into a gate PASS. Electrical measurements were
sponsor-waived. H1's synthetic FIR/VAD tests remain host-only development checks; the 36-tap FIR
+ 3:1 single-slot conversion is now integrated in `audio_product.c`, while VAD/ring helpers retain
their separate host coverage. Device DSP/RMS/STT measurements are software evidence only in
`docs/capture-dsp-measurements.md` (hard <500 us maximum unmet). A 2026-12-26
three-repeat 10-turn continuous physical follow-up check completed 30/30 answers and
30/30 6000 ms silent local closes with capture `CAP-SES ovf=0`; two runs exposed
STT PCM-ring drops (88, 168/28 blocks) while one run was fully lossless, recorded in
`docs/capture-dsp-measurements.md` rather than claimed as a universal pass.

Real upstream and product-runtime tests were blocked by absent configuration at that old increment.
The subsequent [final physical acceptance](product-acceptance.md) supersedes those old status
statements: STT/turn/OpenClaw/TTS, wake/acoustic listening, product configuration/persistence and
backup/restore are complete. This documentation update did not rerun those tests or invent
metric values; the old limits are preserved rather than used as a current product backlog.

## Live device validation update (2026-12-20)

SERIAL-HIL plus REAL-UPSTREAM for LLM/TTS (streamed HTTPS test endpoints) and STT local HTTP:
two consecutive COM7 device chains with the saved 18,606-character system prompt completed
`capturing -> transcribing -> pipeline(llm 200) -> pipeline(tts 200) -> done` with
`PIPE: done llm=200 tts=200` (run 1 `bytes=261164 samples=130560`, run 2 `bytes=629804
samples=314880`). Sanitized stage heap/largest/minimum/stack diagnostics were logged; no `memory`
error, reset or panic occurred. Run 2 reported `TTS-PLAY: dma_ovf=1 result=0`; all other TTS
playbacks in the pair reported `dma_ovf=0 result=0`. Three follow-up silent captures exercised the
overlap guard (`409 busy`) and ended cleanly `no_speech` without panic. Host `ctest` was 10/10 PASS
(HOST-UNIT, unsanitized MinGW GCC 16.2.0) and the full-layout flashed image was `yankivo.bin`
`0xf7630` (sha256 `B7889ACB191BB90D5BA5ABA32D826C6FB9B6F1369114C49F2628C66DE76749DC`).
Limits: the acoustic stimulus was a host 1 kHz WAV played through `winmm`; ACOUSTIC listening,
intelligibility, STT-over-HTTPS and soak/heap-trend acceptance remain **NOT EXECUTED**.
