# Yankivo Phase 1 Requirements — v1.5 Baseline

Status: **Physically accepted working product, 2026-12-25; superseding requirements approved as
documented below.** Original baseline sponsor approval: 2026-11-26.
Supersedes: the v1.4 active clauses and the `01-faz1-v1.3` document set. The legacy filename
`requirements-v1.4.md` is retained deliberately; its contents are **v1.5**, not v1.4.
Scope owner: Project sponsor. Requirements owner: Product Owner.
Document language: English for the whole Phase 1 document set, including code comments.

This document is the single implementation baseline for Phase 1. Where it conflicts with v1.4 or
v1.3, this document wins. Where this document is silent, no requirement exists; do not infer one
from superseded architecture. **At the original 2026-11-26 baseline change** there was no main
product runtime integration or provider credential test, and real-upstream testing was blocked by
unavailable configuration. Those are dated inception conditions, not the current product status.

> **Current disposition (2026-12-25):** the physical product is **ACCEPTED by the end user** for
> end-to-end use, at source baseline `da5d51d`. Real STT/turn/OpenClaw LLM/TTS operation, physical
> WakeNet9s wake/acoustic listening (historical; current selection WakeNet10 `wn10_alexa` “Alexa”), product runtime, configuration/credential persistence and
> backup/restore are complete. See [product acceptance](product-acceptance.md) and
> [implementation supplement](requirements-v1.4-supplement.md), which govern the implemented
> OpenClaw HTTP channel and WakeNet selection. The only named open follow-up is plaintext credential
> storage in NVS. Later execution notes do not delete or retroactively alter historical failures.

### Retired v1.4 gateway contract

The v1.4 OpenClaw **Gateway-agent** integration, `oc.*` fields, `YKV-OC-001` through `YKV-OC-010`,
and their planned tests are **retired contractual history only**. In particular, retired
`YKV-OC-004` (legacy conversation identity) and `YKV-OC-005` (absence of `x-openclaw-model` and
session-key headers) are **not renamed carried-forward requirements**. The `YKV-LLM-*` rules are
new semantics, not aliases or evidence of prior compliance.

**Later approved integration:** at the original baseline date no active OpenClaw channel existed.
The product now uses OpenClaw as an external OpenAI-compatible `/v1/chat/completions` upstream,
implemented as an ordinary device-side HTTP client with configured model/messages and optional
OpenClaw `user`. This is not the retired `oc.*` schema, bundled custom Gateway, agent runtime or
session-header/tool contract. The OpenClaw channel's physical integration is accepted as of
2026-12-25; retired IDs are not relabelled as the evidence for it.

At the original baseline change no acceptance gate had been measured for the new integration.
`NOT MEASURED` in the dated gate template means that particular evidence snapshot, not a present
claim that product work is outstanding. The final [operator acceptance](product-acceptance.md)
now governs current product status. Existing H1/H1b records remain qualified historical evidence;
acceptance does not erase them or manufacture numeric measurements.

---

## 1. System definition

Yankivo Phase 1 is a single firmware product:

```
ESP32-WROOM (NodeMCU-32S) + Google AIY Voice HAT V1
  |-- direct HTTPS --> existing STT service   ({stt.base_url}/audio/transcriptions)
  |-- direct HTTPS --> existing LLM service   ({llm.base_url}/chat/completions)
  `-- direct HTTPS --> existing TTS service   ({tts.base_url}/audio/speech)
```

The turn flow is **wake word -> device capture and VAD -> STT -> direct LLM -> TTS -> audio output**.
OpenAI SDK compatible means only the HTTP request/response envelope specified here. It does **not**
require an OpenAI SDK runtime, a particular SDK agent, or a vendor-specific service implementation.
The device must never call a management endpoint such as `{llm.base_url}/models`.

Hard constraints:

- There is no Yankivo backend, proxy, TypeScript service, database, session server, or helper service.
- There is no device-to-server control protocol. The v1.3 Protocol A (VS01 framing, WebSocket
  `/v1/audio`, HELLO/WELCOME, sequence numbers) does not exist in v1.5.
- The ESP32 is the only client and the only orchestrator. The LLM connection is an ordinary direct
  HTTPS request, without an intervening custom gateway.
- STT, TTS and the selected external OpenClaw LLM service are consumed, not deployed or modified by
  this project. Real hosts, identities and credentials are entered into device NVS and excluded
  from repository records; “unknown” applies to the original configuration-less inception snapshot.
- The device must not contain any concrete vendor name, model identifier, voice identifier, agent
  identifier, hostname or secret as a compiled default. All values marked required are configuration
  read from NVS, the persistent authoritative source.

## 2. Contract history and supersession

The superseded v1.3 server/Protocol-A architecture remains retired. These records are history,
not alternative implementations:

| Historical source | Superseded statement | v1.5 decision |
|---|---|---|
| v1.3 components and data flow | Server session layer; server-orchestrated STT/decision/TTS and WebSocket audio | No server components. WakeWord -> device capture+VAD -> direct STT -> direct LLM -> direct TTS -> audio output. |
| v1.3 device control protocol | WebSocket `/v1/audio`, VS01 framing, HELLO/WELCOME and sequence/session resume | Removed. A provider HTTPS call is not a device control protocol. |
| v1.3 server environment and Python client | Environment-held settings and `OpenAI()` client | Settings come from NVS; HTTPS is implemented by the device. No SDK runtime is required. |
| v1.3 server-held secrets | Keys exist only on the server | Device-held plaintext NVS secrets remain an accepted physical-exposure risk in §6. No encryption is claimed. |
| v1.4 direct OpenClaw Gateway agent contract | `oc.base_url` + agent/conversation identity; gateway may own multi-turn context | Legacy `oc.*` fields/headers retired. Current device has no history; OpenClaw `/chat/completions` uses `llm.*` and may map its own external session with optional configured `user`. |
| v1.4 legacy configuration fields | Individual versioned NVS keys including `cfg.version`, `oc.api_key`, `stt.api_key`, `tts.api_key` | Retired. Physical format is schema-4 opaque `appcfg`; independent `stt/tts/llm.authorization_value` fields and atomic generations apply below. |
| v1.4 old-schema migration and headers | Migrate `oc.*`; retain no-legacy-header rule by renaming it | Retired. Old or unknown configurations fail closed. `YKV-OC-005` is not a header-translation rule to rename. |

The complete new requirements supersede all active v1.4 clauses where wording differs. Old
requirement IDs and test aliases in the traceability matrix are cross-references, not live scope.

---

## 3. Definitions

- **NVS**: ESP32 non-volatile storage. Authoritative for all runtime configuration.
- **appcfg**: the single versioned opaque binary configuration blob described in §4.5.
- **LLM client**: the device's HTTP(S) client calling the configured `/v1/chat/completions`
  upstream. The deployed upstream is OpenClaw; saved extras may include its top-level `user`.
  No Yankivo Gateway, SDK runtime or device-persisted history is introduced.
- **OpenAI-compatible**: the specified HTTP envelope only, not an SDK dependency or a deployed vendor.
- **Current transcript**: the one STT result used for the current turn; no preceding context is bundled.
- **Ring**: fixed-capacity in-memory PCM capture buffer with explicit byte budget.
- **Portal**: the HTTP configuration UI served by the device.
- **AP mode**: device-created open Wi-Fi access point for first setup.
- **STA mode**: device joined to a user Wi-Fi network.
- **Gate**: an acceptance checkpoint with measurable evidence. Status is `NOT MEASURED`
  until a run is recorded.
- **Verification item**: an implementation fact that must be confirmed on hardware before
  it may be treated as fixed. Marked `VERIFY` in this document.

---

## 4. Functional requirements

Every requirement has a stable ID, a phase and an acceptance criterion. "Shall" is
mandatory. Criteria are written so a test can fail them.

### 4.1 Hardware, wiring and power

| ID | Requirement | Phase | Acceptance criterion |
|---|---|---|---|
| YKV-HW-001 | Target hardware is exactly ESP32-WROOM on NodeMCU-32S with Google AIY Voice HAT **V1** (40-pin). | H0 | Build and test log names the board and HAT revision; no V2/Bonnet assumption appears in code or docs. |
| YKV-HW-002 | Pin mapping used is: BCLK GPIO26, LRCLK GPIO25, DOUT GPIO22, DIN GPIO34, AMP_ENABLE GPIO27; HAT physical pins 12/35/40/38/36; 3V3 pin 17; 5 V pin 2 or 4; GND pin 6. | H0 | Firmware pin constants match this list; a wiring checklist is filled in and dated. |
| YKV-HW-003 | `SPKR_L-` is never connected to GND. | H0 | Visual wiring check recorded; checklist item signed. |
| YKV-HW-004 | Exactly one 5 V source is used: USB **or** external 5 V, never both. | H0 | Power checklist records which source was used. |
| YKV-HW-005 | External supply, if used, is regulated 5 V and at least 3 A. | H0 | Supply label/model recorded in the test log. |
| YKV-HW-006 | All wiring is completed while unpowered. | H0 | Checklist confirms power was off during wiring. |
| YKV-HW-007 | Electrical DMM measurement (continuity, pin-36 resistance, loaded voltage) is waived for Phase 1 by explicit sponsor decision. No measurement evidence may be claimed. | Phase 1 | Document states the waiver; no test record claims a DMM result; risk is listed in §6. |
| YKV-HW-008 | AMP_ENABLE active level and the pin-36 mapping must be confirmed by observable behaviour (tone audible only when enabled, silence when disabled) before amplifier control is considered working. | H1 | Tone test shows audible 1 kHz with enable asserted and silence with enable de-asserted. |

### 4.2 Status indication and factory reset

| ID | Requirement | Phase | Acceptance criterion |
|---|---|---|---|
| YKV-UI-001 | Status is shown using onboard LED(s) only. | H1 | Each defined state is observable on the board. |
| YKV-UI-002 | The software-controllable onboard LED and its active level must be verified on the actual board revision. GPIO number and polarity are **not** fixed by this document. | H0 | `VERIFY`: test log names the LED GPIO and active level, or records that only a non-controllable power LED exists. |
| YKV-UI-003 | No short-press production action exists. The only physical production action is factory reset. | H1 | Code review shows no short-press handler; only the 30 s hold path exists. |
| YKV-UI-004 | Factory reset requires BOOT (GPIO0) held for 30 s continuously. | H2a | Hold < 30 s does nothing; hold ≥ 30 s triggers reset. |
| YKV-UI-005 | BOOT must be released before the reboot occurs; the reset action completes only after release. | H2a | Test log shows release-then-reboot ordering. |
| YKV-UI-006 | Factory reset erases Wi-Fi, STT, TTS, direct-LLM settings and secrets, then boots into AP setup. | H2a | After reset, NVS config is absent and AP setup starts. |
| YKV-UI-007 | State indication covers at least: boot, AP setup, STA connecting, idle, capturing, processing, playing, error. Exact blink patterns are an implementation choice; they must be documented. | H1 | Each state is distinguishable and documented in `firmware/README.md`. |

### 4.3 Provisioning: AP, captive portal, persistence

| ID | Requirement | Phase | Acceptance criterion |
|---|---|---|---|
| YKV-PRV-001 | AP mode opens only when: (a) no valid Wi-Fi configuration exists on first setup, or (b) the last configuration attempt was unsuccessful, or (c) factory reset just occurred. | H2a | Each trigger produces AP mode; a normal boot with valid config never does. |
| YKV-PRV-002 | Setup AP is open (no Wi-Fi password). | H2a | AP is joinable without a key. |
| YKV-PRV-003 | Captive portal is automatic: common captive-portal probe requests are redirected to the portal, and DNS capture routes HTTP requests to the device. | H2a | Android, iOS and Windows each show the captive-portal prompt and open the portal, or the documented fallback URL works. |
| YKV-PRV-004 | Portal lists visible networks, accepts SSID and password, and reports join failure with a distinguishable message. | H2a | Wrong password produces a failure message; correct password joins. |
| YKV-PRV-005 | On successful join the AP closes and the device continues in STA mode. | H2a | AP disappears after join; STA link is up. |
| YKV-PRV-006 | Wi-Fi credentials persist in NVS and survive reboot. | H2a | Reboot reconnects without portal interaction. |
| YKV-PRV-007 | If the join attempt fails, the device stays in AP mode so setup can be retried. | H2a | Failed join returns to portal, not to a dead STA loop. |
| YKV-PRV-008 | Portal assets are served from the device, with no CDN, external font, or external script. | H2a | Page loads with WAN blocked; asset size is recorded. |
| YKV-PRV-009 | Portal supports changing Wi-Fi, STT, TTS and direct-LLM settings after setup, and a diagnostics view showing firmware version, IP, RSSI and last error. | H2a | Each field can be read and written after setup. |

### 4.4 Network behaviour in STA mode

| ID | Requirement | Phase | Acceptance criterion |
|---|---|---|---|
| YKV-NET-001 | After setup, the same portal is reachable over HTTP via mDNS. | H2a | Portal opens from a phone and a desktop on the same LAN. |
| YKV-NET-002 | mDNS hostname is stable and documented; on collision the device uses a deterministic suffix. | H2a | Two devices on one LAN are both reachable. |
| YKV-NET-003 | When Wi-Fi is missing, the device retries STA with exponential backoff. AP is **not** reopened. | H2a | 10-minute disconnect test shows repeated retries and no AP. |
| YKV-NET-004 | mDNS failure has a documented fallback (device IP shown in diagnostics/serial, and status indication). | H2a | Test with mDNS blocked still yields a reachable portal. |
| YKV-NET-005 | A conversation turn never starts while the STA link is down. | H4 | Disconnect during idle leaves device idle; no provider request is attempted. |

### 4.5 Configuration model (NVS physical schema 4)

NVS is the persistent authoritative source. The device has no compiled defaults for any value
marked **required**. Missing or invalid required values fail closed and are reported in the portal.

#### Physical NVS layout: schema 4

There is exactly one NVS namespace-owned binary value for each generation slot, not separately
persisted public `cfg.*` fields. All logical dot-separated names below are fields decoded inside
that opaque blob; they are not NVS string keys.

| NVS namespace | NVS key | Type | Meaning |
|---|---|---|---|
| `appcfg` | `submitted` | binary blob | Last completely written candidate, including an internal schema marker = 4 and `generation` u32. |
| `appcfg` | `active` | binary blob | Last committed complete configuration, including schema = 4 and the same `generation` as its commit record. |
| `appcfg` | `meta` | binary metadata | `schema` u16 = 4, `active_generation` u32, `pending_generation` u32, `commit_marker` u32 and protected lengths/integrity metadata. Implementation records the exact fixed-width encoding and integrity algorithm before implementation. |

A submit validates and writes the entire `submitted` blob and its integrity metadata before
recording `pending_generation`. Commit then copies/activates exactly that complete generation into
`active` and writes `commit_marker` and `active_generation` last. A boot accepts only a complete
active blob whose schema, internal/external generation, length and integrity checks match. An
incomplete or unmatched pending generation is never selected. Recovery preserves the last matching
active generation or fails closed: no partly decoded candidate or default substitution is allowed.
Generation comparison uses explicit u32 serial arithmetic including wrap handling; there is no
assumption that a larger wrapped integer is newer. A factory reset erases both blobs and metadata.

No migration is supplied. A schema-1/2/3 or unknown `appcfg`, any old individual NVS configuration
including retired `oc.*`, and any unknown version are rejected at boot and never decoded, migrated
or reused. This explicitly prevents reuse of old gateway secrets. An explicit authorized
first-setup provisioning save replaces an incompatible-schema `appcfg` namespace with a fresh
schema-4 generation 1 so an upgraded device can provision Wi-Fi again; corrupt current-schema
records still fail closed and are never silently overwritten.

| Logical field inside appcfg schema 4 | Type | Required | Meaning |
|---|---|---|---|
| `wifi.ssid` | string <=32 bytes | yes | Station SSID. |
| `wifi.password_value` | secret string <=64 bytes | yes* | Separate Wi-Fi password; public `wifi.password` JSON `null` clears it for open Wi-Fi; missing/empty string retains it. Never returned by GET. |
| `dev.name` | string <=32 bytes | no | mDNS label; deterministic chip-derived default is allowed. |
| `stt.base_url` | string <=192 bytes | yes | Validated absolute HTTPS base ending exactly `/v1`. |
| `stt.model_id` | string <=64 bytes | yes | Value sent as `model`; no compiled default. |
| `stt.authorization_value` | secret string <=192 bytes | yes | **Complete retained HTTP `Authorization` header value**, not a bare token. NVS-only write-only logical field; never a public API field. |
| `stt.lang` | string <=8 bytes | no | Default `tr`. |
| `stt.max_upload_bytes` | u32 | no | Request body cap. |
| `stt.timeout_s` | u16 | no | Request timeout. |
| `tts.base_url` | string <=192 bytes | yes | Independently validated HTTPS base ending exactly `/v1`. |
| `tts.model_id` | string <=64 bytes | yes | Value sent as `model`. |
| `tts.voice_id` | string <=64 bytes | yes | Value sent as `voice`. |
| `tts.authorization_value` | secret string <=192 bytes | yes | Complete retained HTTP `Authorization` header value; NVS-only write-only logical field. |
| `tts.speed` | u16 (x100) | no | Playback speed factor. |
| `tts.timeout_s` | u16 | no | Request timeout. |
| `llm.base_url` | string <=192 bytes | yes | Independently configured absolute HTTPS origin plus exactly `/v1`; no trailing slash. |
| `llm.model_id` | string <=64 bytes | yes | Exact outbound `model` value; no default model, agent or chat identity. |
| `llm.authorization_value` | secret string <=192 bytes | yes | Complete retained HTTP `Authorization` header value; NVS-only write-only logical field. |
| `llm.timeout_s` | u16 1..65535; default 30 | no | Whole-request timeout including DNS, connect/TLS, send and response receive. |
| `sys.log_level` | u8 | no | Must never enable secret or conversation-content logging. |

There are no `llm.max_chars` or `tts.max_chars` fields in schema 4. Text limits are derived
only from device memory, HTTP, NVS and heap budgets, not from arbitrary character counts:
system prompt, transcript, answer and TTS input have no fixed character cap. Persisted optional
test records (`llmtest`/`ttstest`/`stttest`) are bounded by the NVS/JSON budget
(`YKV_LLM_TEST_JSON_MAX` = 24 KiB in the dedicated 64-page `nvs_test` partition, namespace
`testcfg`), prompt/config POST bodies by `YKV_LLM_TEST_REQUEST_BODY_MAX` = 24 KiB,
LLM/TTS/STT responses/requests by
`YKV_HTTP_RESPONSE_MAX` (16 KiB) or the measured heap budget, and TTS input is not rewritten for a
speech provider: it is split at sentence/word boundaries into ~180-scalar provider pieces with no
piece-count cap. Provider-specific text conventions belong in the saved LLM system prompt, not in
on-device text preparation.

#### Base URL and portal secret-input rules

For each of `stt`, `tts` and `llm`, `{service}.base_url` is independently configured and syntactically
validated. It must use absolute `https://`, and its host must be a DNS hostname or IPv4 address with
an optional decimal port. The path must be exactly `/v1` (not `/v1/`). Reject HTTP and other schemes,
userinfo, embedded credentials, empty host, invalid IPv4/DNS/port, query, fragment, control characters,
whitespace, backslash, percent-encoded path tricks and every additional path component. A URL such as
`https://<service-host>/v1` is a documentation template only; `configured-host.example` is the only
concrete example hostname and is reserved, not a supplied provider. The only constructed upstream
URLs are the exact suffixes `/audio/transcriptions`, `/chat/completions` and `/audio/speech` on their
respective bases. There is no endpoint discovery or request to `/models`.

The UI has a **separate `Authorization` JSON input for each service**. The logical public POST input
is `{service}.headers_json`; it is an input-only JSON-text control, not the name of an NVS field and
not a source of extra outbound headers. The parsed JSON value must be exactly an object with the single
member:

```json
{"Authorization":"<nonempty visible ASCII 32..126, with at least one nonspace>"}
```

The value is the complete header value; there is no automatic Bearer prefix, header translation or
secret normalization. Reject a duplicate `Authorization` member, any other member (including alternate
header names), nested/array/null/non-string values, empty/all-space values, any character outside ASCII
32..126, and every CR/LF or additional whitespace outside JSON syntax that would permit ambiguity. A
parser must reject duplicate object members before building a header. The UI and POST error responses
must never echo the submitted value; logs and evidence must never contain a token or header value.

On POST, a missing `{service}.headers_json` or a JSON `""` value **retains the previous secret** and
does not delete it; at initial configuration a required absent secret fails closed. A nonempty value
must pass the exact-object rule before replacing the old secret. The separate public **`wifi.password`**
JSON control (not `{service}.headers_json`) accepts JSON `null` to clear the Wi-Fi password for open
Wi-Fi; missing field or empty string retains it. A service-secret empty string never clears that
service's credential. The actual NVS-only Wi-Fi secret remains the logical `wifi.password_value`.

GET and rendered portal responses never return any secret, `headers_json`, `authorization_value`, or
masked/generated re-presentation of a secret. For each service they expose only
`{service}.headers_configured` boolean; Wi-Fi exposes only `password_configured` boolean. Secret values
are write-only. `{service}.authorization_value` is documentation of the retained **actual** header value
inside NVS only, never a public GET/POST field. Portal manipulation copies are overwritten in RAM as
feasible without delaying atomic persistence; this is a best-effort hygiene action and no exception to
the accepted plaintext-NVS risk. No plaintext credential is compiled into build defaults.

Rules:

| ID | Requirement | Acceptance criterion |
|---|---|---|
| YKV-CFG-001 | All runtime configuration is decoded from a valid schema-4 `appcfg` active blob at boot. No provider, model, voice, agent, host or key literal exists in source, binary defaults or portal markup. | Repository and binary string audit finds none; only logical field names and approved placeholders appear. |
| YKV-CFG-002 | Missing or invalid required field ⇒ device does not start a conversation loop; it reports the field. | Boot with a required secret removed shows the field name and stays in a safe state. |
| YKV-CFG-003 | Schema-4 configuration uses complete submitted/active blobs with u32 generations and a final commit marker; partial writes never activate a half-valid configuration. | Fault-injected submit/commit/boot cases preserve the last valid generation or fail closed, never select partial JSON/old secrets. |
| YKV-CFG-004 | `headers_json` is strict input-only per-service JSON; actual values are retained only as `.authorization_value`. GET has configuration booleans only, and no secret or masked/generated secret representation is returned. Missing/empty secret retains; password null separately clears Wi-Fi. | Exact grammar, duplicate/other headers, ASCII/bounds, no-echo/readback and all retain/password-clear cases pass. |
| YKV-CFG-005 | Schema changes use schema 4 `appcfg`. Older, downgraded or unknown configurations fail closed with no migration or old-secret reuse. | Unknown/old submitted and active data are rejected without silently migrating or entering a turn; an explicit authorized provisioning save replaces an incompatible-schema namespace with fresh schema-4 generation 1, while corrupt schema-4 records fail closed. |

### 4.6 Security posture and accepted risks

| ID | Requirement | Phase | Acceptance criterion |
|---|---|---|---|
| YKV-SEC-001 | Upstream TLS certificate validation is mandatory for STT, TTS and LLM. Disabling validation is not a supported option. | H2b | A wrong/expired certificate fails the request; no bypass switch exists. |
| YKV-SEC-002 | SNTP time sync is required before TLS requests; failure is reported and blocks the turn. | H2b | Boot with SNTP blocked produces a clear error, not an unvalidated request. |
| YKV-SEC-003 | Logs never contain secrets or conversation content. Diagnostics may contain status codes, timings, sizes and error IDs. | H2b | Log audit with a live turn shows no key, transcript or response text. |
| YKV-SEC-004 | Phase 1 explicitly accepts the risk of unencrypted NVS/flash and of an unauthenticated, open HTTP portal. Portal authentication/CSRF protection is **out of scope** for Phase 1 by sponsor decision. | Phase 1 | Document records the acceptance; no claim of portal authentication is made. |
| YKV-SEC-005 | Physical access is treated as a full-compromise boundary in Phase 1. | Phase 1 | Risk statement present in README security section. |
| YKV-SEC-006 | No credential is committed to the repository or written to a build artifact other than the device's own NVS. | Phase 1 | Secret scan of repo and build output is clean. |

### 4.7 Audio capture, ring and DSP

| ID | Requirement | Phase | Acceptance criterion |
|---|---|---|---|
| YKV-AUD-001 | Microphone capture is I2S at 48 kHz, stereo, 32-bit slot (S32_LE), matching HAT V1. | H0 | Raw capture is produced and its format documented. |
| YKV-AUD-002 | Meaningful bit position inside the 32-bit slot is verified by inspecting captured samples; a shift is applied only if evidence requires it. | H1 | `VERIFY`: test log states the observed alignment and the chosen shift. |
| YKV-AUD-003 | Device converts to 16 kHz mono s16le for STT using decimation plus an adequate low-pass filter, not decimation alone. | H1b | Shared 36-tap Q15 FIR + 3:1 single-slot converter is in production `audio_product.c`; host alias/slot/scale tests pass and controlled 20-word STT/RMS measurements are recorded as software evidence only. |
| YKV-AUD-004 | A 1 kHz tone test proves the amplifier path independently of the microphone path. | H1 | Tone audible; no tone when AMP_ENABLE is inactive. |
| YKV-AUD-005 | Capture uses a bounded ring with an explicit byte budget. Target utterance length is 12 s (16 kHz × 2 B × 12 = 384 000 B); this is a target, not a claim that it fits internal RAM. Actual placement must be measured. | H2c | Memory report states achieved capacity and buffer placement. |
| YKV-AUD-006 | The ring never overflows silently: overflow truncates by documented policy and flags the turn. | H1b | Overrun test shows truncation and a flagged result. |
| YKV-AUD-007 | Voice activity detection is device-side and energy-based, with parameters as initial values: arming 1500 ms, speech start 250–300 ms, silence close 800 ms, no-speech cancel 5 s, max command 12 s, post-roll 150–200 ms, cooldown 500 ms. | H1b | Each parameter is configurable or documented as fixed; a timing test log exists. |
| YKV-AUD-008 | Microphone capture is stopped for the entire playback of a response; the device must not trigger on its own output. | H4 | No self-trigger during 20 consecutive playbacks. |

### 4.8 Direct STT client

| ID | Requirement | Phase | Acceptance criterion |
|---|---|---|---|
| YKV-STT-001 | STT is called directly at `{stt.base_url}/audio/transcriptions` over HTTPS. | H3 | Request observed at the configured host; no intermediate Yankivo service. |
| YKV-STT-002 | Request is `multipart/form-data` with an explicit filename, content type and `Content-Length`. Body is assembled from the bounded ring; no chunked upload is required. | H3 | Server receives a complete, correctly sized body. |
| YKV-STT-003 | Streaming upload from the ring is preferred where it can be done without chunked transfer; if not possible, a single bounded body is used. The server is not assumed to support streaming. | H3 | Implementation notes state which mode is used and why. |
| YKV-STT-004 | Fields sent: `model` from NVS, `language` (default `tr`), `response_format=json`, `temperature=0`. Audio is 16 kHz mono s16le wrapped in a WAV container. | H3 | Mock endpoint validates every field and the WAV header. |
| YKV-STT-005 | Response text is read from the JSON `text` field and normalized to one safe UTF-8 line: invalid UTF-8 bytes, controls and invisible format characters are dropped, whitespace is collapsed and ends are trimmed; printable content is preserved. | H3 | Parsing test covers empty, control-only, invalid-byte, printable-Unicode and buffer-bound results. |
| YKV-STT-006 | Result shorter than 2 characters or punctuation-only ⇒ no LLM call, no TTS call, turn ends quietly with a status indication. | H3 | Test shows zero downstream requests. |
| YKV-STT-007 | `language` rejection by the server is a configuration/compatibility error; the device must not silently drop the field. | H3 | Mock returning 400 for `language` produces an explicit error. |
| YKV-STT-008 | Body size is checked against `stt.max_upload_bytes` before sending; oversized input is rejected locally. | H3 | Oversize test produces no network request. |

### 4.9 Direct TTS client

| ID | Requirement | Phase | Acceptance criterion |
|---|---|---|---|
| YKV-TTS-001 | TTS is called directly at `{tts.base_url}/audio/speech` over HTTPS. | H4 | Request observed at the configured host; no intermediate service. |
| YKV-TTS-002 | Request fields: `model`, `voice`, `input`, `response_format=wav`, `speed`. Model and voice come from NVS. | H4 | Mock endpoint validates the JSON body. |
| YKV-TTS-003 | Input text has no fixed character cap; it is not rewritten for a speech provider, but split at sentence/word boundaries into ~180-scalar pieces with no piece-count cap and limited only by the request/heap budget. Provider-specific text guidance belongs in the LLM system prompt. | H4 | Long-text test shows complete concatenated playback with no truncation. |
| YKV-TTS-004 | Only WAV output is accepted. Compressed formats are not supported in Phase 1. | H4 | Non-WAV response is rejected with a clear error. |
| YKV-TTS-005 | WAV `fmt ` and `data` chunks are validated before playback; malformed or truncated audio is rejected. | H4 | Corrupt-header and truncated-body tests fail cleanly. |
| YKV-TTS-006 | Playback is streamed: audio is consumed and played in bounded chunks, not buffered as a whole response. | H4 | Peak heap during playback stays within the H2c budget. |
| YKV-TTS-007 | Sample rates 16, 24 and 48 kHz are resampled with a bounded converter to 48 kHz stereo 32-bit for I2S. | H4 | Each rate produces correct pitch and duration on hardware. |
| YKV-TTS-008 | Amplifier sequence: start I2S TX → wait 5–10 ms → AMP_ENABLE high → send PCM → AMP_ENABLE low → stop TX. AMP_ENABLE is low on every error path. | H4 | Sequence captured in logs; error-path test leaves amplifier off. |
| YKV-TTS-009 | At most three external TLS sessions exist, used sequentially, never concurrently. | H2c/H4 | Memory and connection report shows no overlap. |

### 4.10 Direct LLM client

| ID | Requirement | Phase | Acceptance criterion |
|---|---|---|---|
| YKV-LLM001 | The device calls only `{llm.base_url}/chat/completions` directly over validated HTTPS. It sends the exact retained `llm.authorization_value` as the sole `Authorization` header value, with no other custom authentication/session/gateway header and no credential in URL/body. | H4 | Sanitized header-name/body audit proves exact path, retained-value use without transformation, no additional auth identity and no intermediate service. |
| YKV-LLM002 | Request and response are bounded non-streaming JSON using the frozen envelope below, with buffers sized dynamically from the request/heap budget (no fixed transcript character cap) and a mechanical 16,384 B complete response-body input cap. Response Content-Type must be JSON and `choices[0].message.content` a nonempty string with no fixed character cap. Wrong Content-Type, empty or multi-element `choices`, wrong shapes/types, malformed JSON, streaming, truncation, oversized content or responses exceeding the cap are rejected; no partial answer reaches TTS. | H4 | Host parser and device mock cases distinguish parse acceptance from truncation/cap rejection for each listed invalid shape. |
| YKV-LLM003 | Outbound `model` is the configured LLM model; there is no compiled/default provider model, automatic model discovery or `/models` call. Approved OpenClaw configuration may include its optional top-level `user` session key but no device-side history or bundled agent runtime. | H4 | Request/config audit shows configured model and permitted `user`, with no management request or fallback identity. |
| YKV-LLM004 | No tools, tool choices, function calls or execution are requested or performed. Tool-related messages and replies (`tool_calls`, tool/function messages, finish reasons requiring a tool, or non-text tool JSON) are rejected, never treated as an answer. | H4 | Tool-shaped request/response fixtures are rejected without tool execution or TTS text forwarding. |
| YKV-LLM005 | Cancellation closes the existing HTTP socket, releases request resources and starts no second HTTP cancellation or replacement request. | H4 | Cancel test shows one request/socket close and no subsequent request for that turn; next turn can use a fresh socket. |
| YKV-LLM006 | Each request carries text: optional saved `system_prompt` followed by current transcript in exactly one `role=user` message, plus configured `model`, `stream=false` and approved test-record extras. The OpenClaw `user` top-level field is permitted; there is no device-side assistant/tool/history message, cross-service credential or audio data. | H4 | Body audit finds the configured fields, optional system/current-user message and permitted session key, without device-held conversation history. |
| YKV-LLM007 | Upstream connect/read/overall timeout, HTTP status error, TLS failure, disconnect or response validation failure ends the turn safely with an error indication and idle/recoverable state; the next valid turn works. | H4 | Controlled fault matrix shows bounded failure, no hang/reboot/amplifier enable/partial TTS and next-turn recovery. |
| YKV-LLM008 | No transcript, answer or request history is persisted on the device or sent in later turns. Each device request contains the current transcript only. A configured OpenClaw `user` may intentionally select its external session; that server-side behavior is separate from the device store. | H4 | Device/NVS audit shows no transcript/answer history deployment. The configured session key is not misreported as a device conversation archive. |
| YKV-LLM009 | STT, LLM and TTS hostname, port/path and complete Authorization value are independently configured under their own logical fields. No shared auth object, cross-service secret forwarding, custom alternate header or secret alias is allowed; each service obeys the §4.5 strict per-service `headers_json` input grammar. | H4/CFG rules | Different hosts/credentials per service yield isolated outbound requests; malformed/duplicate/alternate headers are rejected without update, disclosure or use by another service. |

The deployed LLM request is a UTF-8 JSON object with configured `model`, optional
`role=system` and exactly one `role=user` current-text message in `messages`, and `stream:false`.
The saved test-record chain may append validated JSON extras, including OpenClaw's optional
top-level `user`; the shared pipeline uses those stored extras. The `appcfg` `turn.c` route uses
its strict configuration fields plus saved system prompt. **OpenAI SDK compatible means this HTTP
envelope only, not an SDK runtime.** Outbound headers are HTTP framing/TLS essentials,
`Content-Type: application/json`, optional `Accept` and configured Authorization values. Old
`oc.*` custom Gateway-agent/session headers are not reintroduced, and no device-side transcript
history is persisted. The former baseline's blanket prohibition of any OpenClaw session identifier
is superseded only for this intentional external-session mapping.

The **mechanical response-byte cap is 16,384 bytes (`YKV_HTTP_RESPONSE_MAX`) for the entire HTTP
response body**. A declared `Content-Length` above the cap, cumulative received bytes above the cap,
EOF before complete JSON, declared-length mismatch, premature termination or any truncation is a
parse failure. The device may receive a bounded chunked body but never treats streaming SSE/chat
events as a response. This cap is a frozen parser/input bound, **not a measured memory claim** about
WROOM capacity.

Text paths have **no fixed character limit** in schema 4. Serialized LLM/TTS request buffers are
sized dynamically per request from the actual content length plus the JSON envelope
(`ykv_json_llm_request_size`/`ykv_json_tts_request_size`), and local requests that do not fit the
allocation/heap budget are rejected rather than truncated into JSON; ordinary UTF-8 is preserved and
only required control/quote/backslash characters are escaped. The saved system prompt and the
current transcript are bounded only by their storage/request/heap budget (system prompt persisted
inside the 24 KiB NVS/JSON `llmtest` budget in the dedicated `nvs_test` partition; request bodies
at most 24 KiB by `YKV_LLM_TEST_REQUEST_BODY_MAX`). H2c must still measure actual allocations and
headroom.

A success response must have JSON Content-Type (`application/json` with optional parameters or a
standards-compliant structured `+json` type), a top-level object with exactly a one-element `choices`
array, `choices[0]` an object with object `message`, and `choices[0].message.content` a JSON **string**.
Null, numeric, array/object, missing/empty/whitespace content, extra `choices` entries and tool-related
fields are rejected. Content is rejected rather than truncated when it exceeds the mechanical response
byte cap, not an arbitrary character cap. Unknown non-tool metadata is ignored within the byte bound.
Complete bounded parsing precedes any TTS call.

### 4.11 WakeWord

| ID | Requirement | Phase | Acceptance criterion |
|---|---|---|---|
| YKV-WAKE-001 | H4 requires a ready pre-trained **English** wake model embedded in firmware. **Superseding implementation selection:** ESP-SR WakeNet10 `wn10_alexa` (“Alexa”), replacing the original microWakeWord candidate and the earlier WakeNet9s `wn9s_hijason` selection. No custom Turkish model, no training, no fine-tuning. | H3b | Firmware packages the locked ESP-SR 2.6.2 model, with provenance/notice in [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md); physical wake detection is accepted (historical “Hi, Jason” on WakeNet9s; current “Alexa” on WakeNet10). |
| YKV-WAKE-002 | Model source and third-party provenance are documented. | H3b | The modeled component/version and source are recorded; redistribution licence obligations require the normal build/package compliance check. |
| YKV-WAKE-003 | The exact model file and wake phrase are selected and verified by implementation. | H3b | Selected: `wn10_alexa`, phrase “Alexa” (superseding historical `wn9s_hijason`/“Hi, Jason”); the packaged model and physical detection have been validated. |
| YKV-WAKE-004 | Wake detection uses 16 kHz, 10 ms frames consistent with the microphone pipeline. | H3b | Frame timing matches capture. |
| YKV-WAKE-005 | Physical wake performance is accepted by the end user. Numerical FAR/FRR values are not claimed unless an actual measurement table supplies them. | H3b | Physical wake detection and following STT chain accepted (historical “Hi, Jason”; current “Alexa”); no unmeasured rates are invented. |
| YKV-WAKE-006 | Wake is disabled during playback and during processing. | H3b | No wake event during playback tests. |
| YKV-WAKE-007 | A controlled test trigger exists for H1–H3 so a turn can be started before wake is integrated. It is not a shipped user feature. | H1 | Trigger documented and removable by build flag. |

### 4.12 Turn orchestration, errors and recovery

| ID | Requirement | Phase | Acceptance criterion |
|---|---|---|---|
| YKV-SYS-001 | Device states: `boot, ap_setup, sta_connecting, idle, arming, capturing, uploading, waiting, playing, error`. | H4 | Every state is reachable and logged. |
| YKV-SYS-002 | A turn is: wake/trigger → capture with VAD → STT → LLM → TTS → playback → idle. | H4 | 10/10 quiet-room turns complete. |
| YKV-SYS-003 | Any failure returns the device to `idle` (or `error` with recovery) without reboot and without leaving the amplifier enabled. | H4 | Fault injection for each error ID passes. |
| YKV-SYS-004 | Watchdog covers network waits and playback; a hung turn is aborted. | H4 | Induced hang is aborted. |
| YKV-SYS-005 | No secrets, transcripts or response text are logged at any level. | H4 | Log audit passes. |
| YKV-SYS-006 | A full turn must not require the portal to be open. | H4 | Portal closed during 10-turn test. |

---

## 5. Error taxonomy

Error IDs are device-local. They are not a wire protocol and must not be presented as one.

| ID | Condition | Device behaviour |
|---|---|---|
| `YKV-E-CFG-MISSING` | Required NVS field absent/invalid | No turns; portal shows field; status error. |
| `YKV-E-CFG-WRITE` | NVS write failed | Keep previous config; report failure. |
| `YKV-E-WIFI-JOIN` | STA join rejected | Return to portal (first setup) or retry with backoff. |
| `YKV-E-WIFI-LOST` | STA link dropped | Backoff reconnect; no AP reopen; no turn starts. |
| `YKV-E-SNTP` | Time not synchronized | Block TLS requests; report. |
| `YKV-E-TLS` | Certificate/handshake failure | Abort request; report; no bypass. |
| `YKV-E-STT-HTTP-4XX` | 400/401/403/413 | No retry; report specific class. |
| `YKV-E-STT-429` | Rate limited | Bounded backoff, limited attempts, then fail turn. |
| `YKV-E-STT-5XX` | Server error | Limited attempts, then fail turn. |
| `YKV-E-STT-TIMEOUT` | No response in time | Abort socket; fail turn. |
| `YKV-E-STT-PARSE` | Missing/empty `text` | Treat as empty transcript; end turn quietly. |
| `YKV-E-TTS-HTTP` | Non-2xx from TTS | Fail turn; amplifier stays off. |
| `YKV-E-TTS-FORMAT` | Not WAV / bad `fmt`/`data` | Reject; fail turn. |
| `YKV-E-TTS-RESAMPLE` | Unsupported rate | Reject; fail turn. |
| `YKV-E-LLM-HTTP` | Non-2xx from direct LLM | Fail turn; report. |
| `YKV-E-LLM-TIMEOUT` | Direct LLM timeout | Close socket; fail turn. |
| `YKV-E-LLM-RESPONSE` | Wrong JSON Content-Type, invalid shape/content type, tool reply, truncation or oversize | Reject entire answer; fail turn; no execution/TTS. |
| `YKV-E-AUD-OVERRUN` | Ring overflow | Truncate per policy; flag turn. |
| `YKV-E-AUD-NOSPEECH` | No speech within 5 s | End turn quietly. |
| `YKV-E-MEM` | Allocation failure | Abort turn; return to idle. |
| `YKV-E-CANCEL` | User/factory-reset cancel | Close active socket; stop playback; idle. |

---

## 6. Accepted risks (Phase 1, sponsor-approved)

| Risk | Acceptance | Residual handling |
|---|---|---|
| Unencrypted NVS/flash containing provider and direct-LLM secrets | Accepted | Physical access treated as full compromise; no encryption claimed. |
| Open, unauthenticated HTTP portal, including after setup | Accepted | Portal auth and CSRF protection explicitly out of scope; LAN-only exposure assumed but not enforced. |
| Open setup AP visible to nearby devices | Accepted | AP window limited to setup/failed-config/reset; closes on join. |
| No DMM verification of wiring, pin 36, or loaded voltage | Accepted | Wiring completed unpowered; behavioural tone test only; no measurement claim. |
| English wake word in a Turkish product | Accepted | Documented limitation; no custom model in Phase 1. |

These risks are documented in the repository security/limitations section now that implementation
has landed. They must not be described as mitigated.

---

## 7. Out of scope (Phase 1)

- Any Yankivo backend, proxy, bridge, database, or helper service.
- Protocol A or any device↔server control protocol.
- Portal authentication, CSRF protection, and HTTPS for the local portal.
- NVS/flash encryption or secure element.
- Acoustic echo cancellation, barge-in, full duplex conversation.
- Multi-user, speaker diarization, remote internet access.
- Persistent storage or archive of audio or transcripts.
- Custom wake-word training or Turkish wake word.
- Tool execution on the device or service-side tools requested by the device.
- A bundled **OpenClaw Gateway**, plugin runtime or the retired `oc.*` agent/session-header/tool
  contract. The external OpenClaw `/v1/chat/completions` HTTP channel is implemented and accepted;
  no other integration path or repository-side OpenClaw service is required.
- Device-persisted conversation history, SDK runtime, bundled custom Gateway and management
  `/models` calls. The device does not archive transcripts/answers; its optional OpenClaw `user`
  may intentionally select external session context.
- Streaming LLM responses in the normal direct/shared pipeline. A development panel reader can
  tolerate an upstream that still emits SSE; the normal request is `stream:false`.
- Compressed TTS formats.
- OTA updates, enclosure, multi-device management.
- Modification of the existing STT, TTS, or direct LLM services.
- Any dependency on developer analysis tools at runtime.

Host microphones and speakers may be used for acoustic testing without further approval per
test. Developer analysis tools are allowed for test only and must not become a runtime
dependency.

---

## 8. Budgets and measurable gates

### 8.1 Latency budget (targets, not measured)

| Stage | Target |
|---|---|
| VAD close detection | 800 ms |
| Wi-Fi/network (LAN) | < 30 ms |
| STT, 5 s audio | < 1.2 s |
| Direct LLM full answer | < 800 ms |
| TTS first audio | < 400 ms |
| Total speech-end → audio-start | no committed number; measured and reported |

No total is promised. Any later commitment requires a measured run and sponsor approval.

### 8.2 Memory budget

| Item | Constraint |
|---|---|
| Capture ring | 12 s target = 384 000 B at 16 kHz mono s16le; placement measured |
| Concurrent external TLS | 3 maximum, sequential only |
| TTS playback | bounded chunks; no whole-response buffering |
| LLM HTTP | request buffers sized dynamically per request from the heap budget; complete response-body input cap 16,384 B (`YKV_HTTP_RESPONSE_MAX`); no fixed character caps; memory headroom unmeasured |
| Wake model arena | measured at H3b |
| Heap floor | recorded per turn and over soak |

The board reports a ~110,592-byte largest free block. Long-prompt test-config saves, loads and
LLM/TTS request serialization therefore avoid redundant JSON trees, prompt copies and geometric
print buffers; host allocation-budget tests model that ceiling for the 18,606-character prompt
within the 24 KiB JSON/NVS and POST-body budgets. This is software budget evidence only; actual
device heap headroom and soak trends remain unmeasured.

### 8.3 Acceptance criteria (targets until measured)

| Metric | Target |
|---|---|
| Turkish WER, quiet | ≤ 15 % |
| Turkish WER, noisy (~10 dB / ~5 dB SNR) | ≤ 25 % |
| Early cut-off (word loss) | < 2 % of sentences |
| Missing segment rate | < 1 % |
| End-to-end P50 / P95 | measured; no fixed pass number |
| Disconnects in 1 h soak | 0 target |
| Recovery after provider 429/5xx | next turn works |

WER set: 20 clean + 10 noisy Turkish sentences, hand-written reference transcripts,
measured with `jiwer` or equivalent, recorded per condition.

---

## 9. Milestones and gates

Every gate status below was **NOT MEASURED at the original baseline snapshot**. Current product
acceptance is separately **ACCEPTED (operator physical confirmation, 2026-12-25)**; this does not
rewrite an old failed capture or invent a missing measurement. “Product accepted” and “numeric
field populated” are separate facts. The table remains the original procedure/gate template, not
an outstanding-work list. See [product acceptance](product-acceptance.md) for completed scopes.

| Gate | Scope | Exit criteria | Status |
|---|---|---|---|
| **H0 — Hardware baseline** | Board/HAT identity, wiring unpowered, pin map, LED verification, power source choice | Existing board/wiring checks plus physical product use; exact LED/electrical fields remain documentary evidence limits, not a functional backlog | Physical product ACCEPTED 2026-12-25; old unpopulated fields not measured here |
| **H1 — Raw capture and speaker path** | I2S microphone capture, amplifier/Voice HAT playback | Original raw diagnostic failures retained; physical product recording, listening and playback are now accepted | Physical production path ACCEPTED 2026-12-25; historical raw diagnostic result unchanged |
| **H1b — DSP** | 48k/32 stereo → 16k mono s16le, filtering, VAD timing, ring overflow policy | Original proposal: host tests only; deployed recording uses shared 36-tap FIR + 3:1 single-slot converter integrated; device measurements are software evidence only (hard <500 us maximum remains unmet; see measurement record) | Historical host-only template; production speech ACCEPTED 2026-12-25 |
| **H2a — Portal and provisioning** | AP triggers, captive portal, network selection, persistence, AP close, mDNS portal, BOOT reset, STA backoff with no AP reopen | End user confirms working configuration/store/restore integration; fine-grained original fields remain historical evidence metadata | **Configuration ACCEPTED 2026-12-25**; old detailed template fields not retroactively filled |
| **H2b — TLS and time** | SNTP, CA validation for three upstreams, secret-free logs | Working real connection chain uses STA/time readiness and CA validation for HTTPS; configured HTTP development path remains explicit | Physical integration ACCEPTED 2026-12-25; negative-case fields not populated here |
| **H2c — Memory feasibility** | Record/upload, sequential upstream requests, streaming TTS, wake arena | Bounded production implementation successfully supports the accepted PSRAM-less device; heap metrics remain separately reported | Physical integration ACCEPTED 2026-12-25; numeric memory fields not populated here |
| **H3 — STT** | Direct `/v1` STT, multipart/fast streamed body, transcription handling | Real physical speech reaches configured STT within the accepted end-to-end turn; numeric WER is not invented | **ACCEPTED 2026-12-25**; numeric WER not populated by this declaration |
| **H3b — Wake** | Pre-trained English model (implemented: ESP-SR WakeNet10 `wn10_alexa` “Alexa”; historical WakeNet9s `wn9s_hijason`), license notice, FAR/FRR measurement, wake disabled in playback | Physical wake accepted; numeric measurement table uses actual supplied records only | Physical ACCEPTED 2026-12-25; numeric fields not populated by this declaration |
| **H4 — End-to-end** | Wake → capture → STT → OpenClaw LLM → TTS → playback, recovery and return to listening | Physical end-to-end product acceptance; precise counts/timings retained only where recorded | **ACCEPTED 2026-12-25**; numeric fields not populated by this declaration |
| **H5 — Operational resilience** | Original template: 1 h soak, Wi-Fi loss, provider 429/5xx/timeout, LLM restart, memory trend | End user accepted real-world product operation and states no outstanding product item. No exact soak duration or fabricated trend is inferred | **ACCEPTED 2026-12-25**; numeric trend fields not populated by this declaration |

Ordering rule: H1 closes before any provider integration. H2a and H2b close before H4.
H2c closes before H4 because sequential-TLS and ring placement are hard limits.

---

## 10. Verification items (`VERIFY`)

These items were deliberately open at the baseline. Implemented facts are now fixed where known;
remaining raw-diagnostic/measurement details are not uncompleted product work.

| Item | Original verification purpose |
|---|---|
| Onboard LED GPIO and active level, or absence of a software-controllable LED | Original board-revision detail; no invented GPIO. Portal state reporting is the accepted product interface. |
| 32-bit I2S slot alignment / required shift | Fixed representation contract: production input is signed PCM16 in bits 31:16 (`pcm16 << 16`), selected slot filtered by the shared 36-tap Q15 FIR; no external meaningful-bit calibration is claimed. |
| Wake model file, wake phrase and provenance | **Resolved:** ESP-SR 2.6.2 WakeNet10 `wn10_alexa`, “Alexa” (historical selection WakeNet9s `wn9s_hijason`, “Hi, Jason”). |
| Achieved ring capacity and buffer placement | Original 12 s target. Deployed bounded shared-record capture and 192044-byte product arena are described in the implementation supplement and firmware source. |
| mDNS hostname collision policy details | Original deterministic-policy requirement; implemented `yankivo.local` with configured hostname/IP fallback remains the documented normal operation. |

---

## 11. Definition of Done (Phase 1)

**Final disposition: DONE / PHYSICALLY ACCEPTED by the end user on 2026-12-25.** The completed
product implementation and its acceptance take precedence over the original planned evidence
checklist below. Only plaintext credential storage in NVS remains a tracked follow-up; no numeric
laboratory result is inferred. See [product acceptance](product-acceptance.md).

The original Definition-of-Done checklist was:

1. All gates H0–H5 are measured with recorded evidence.
2. No concrete vendor, model, voice, agent, host or key literal exists outside NVS values;
   repository, binary and portal audits are clean.
3. The device performs wake → capture → direct STT → direct LLM → direct TTS →
   playback without any Yankivo service.
4. Every error in §5 returns the device to a safe idle state with the amplifier off.
5. TLS validation and SNTP are enforced with no bypass.
6. The supersession table remains accurate and no superseded architecture is reintroduced.
7. Accepted risks in §6 are documented as accepted, not mitigated.
8. All Phase 1 documentation and code comments are in English.
9. Third-party notices include the wake model and any bundled library licenses; component provenance
   is recorded, and redistribution obligations remain normal package-compliance requirements.

## 12. Change control

Any change to a `YKV-*` requirement, a gate, an accepted risk, or the out-of-scope list
requires a sponsor decision recorded in this document with a new **appcfg schema** note when it
affects persisted configuration. The v1.5 configuration change is schema 4; unknown/older schemas
are rejected, not migrated.
