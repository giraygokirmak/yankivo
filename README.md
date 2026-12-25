# Yankivo

<div align="center">
  <img src="assets/brand/yankivo-logo.svg" alt="Yankivo" width="760">

  **An ESP32-WROOM voice interface for OpenClaw**

  Listen. Think. Echo.
</div>

> **PRODUCT ACCEPTED — END-TO-END OPERATOR CONFIRMATION (2026-12-25).** The end user tested the
> physical device and accepted it as a working end-to-end product: **“Hi, Jason” wake →
> acknowledgement chime → Voice HAT capture → STT → OpenClaw `/v1/chat/completions` → TTS →
> Voice HAT playback → idle/listening again**. The STT → turn → LLM → TTS real-upstream chain,
> OpenClaw channel integration, ESP-SR WakeNet physical detection, product runtime, credential/config
> persistence and plaintext backup/restore are all in active use and their acceptance tests are
> **COMPLETE / ACCEPTED** by operator declaration.
>
> This record supersedes all earlier repository statements that these flows were unimplemented,
> untested, blocked, missing credentials or awaiting acoustic/product acceptance. Those dated
> statements remain below only as historical development evidence; they are not outstanding work.
>
> **Only tracked follow-up:** Wi-Fi/provider credentials in NVS are stored **unencrypted, as
> plaintext**. Physical extraction can therefore recover them; this is the sole open product-risk
> tracking item, and current acceptance does not imply that encryption exists.
>
> **Operational scope:** wake is available only while Wi-Fi/time are ready and no capture, upstream
> processing, playback, configuration or backup operation is active. The 120 ms cue is emitted only
> for an accepted wake start, before microphone capture; panel starts, rejected starts and manual
> playback do not produce it. Capture uses Voice HAT I2S slot 0 and ends on configured silence
> (`silence_ms`, default 600 ms) or an explicit stop. Completed TTS playback opens a new
> microphone observation window without another wake phrase or chime, only after successful
> physical playback teardown. The first-turn 6000 ms no-speech rule is shared by every
> subsequent turn; there is no separate adjustable follow-up timeout or disabled legacy mode,
> and microphone warm-up is included. Speech then runs the same STT/LLM/TTS chain, and each
> successful answer renews that loop; no speech during those 6 s closes locally without an STT request. The STT panel shares
> the downstream chain. HTTP is supported for configured service development/LAN use; HTTPS uses
> certificate validation. No host Python process or custom Yankivo backend is required.
>
> See [final physical acceptance](docs/product-acceptance.md),
> [the shared 6000 ms follow-up report](docs/shared-followup-6000ms-report.md) and
> [the implementation supplement](docs/requirements-v1.4-supplement.md). Detailed older H1 records
> remain preserved as history.

The product is one locally configured ESP32-WROOM/NodeMCU-32S with a Google AIY Voice HAT V1.
The name combines the Turkish word "yankı" (echo) with the idea of voice.

## Using the working device

1. Join `yankivo-setup` on an unconfigured device and save Wi-Fi through the portal. A verified
   configuration subsequently boots in STA mode. The portal is also reachable by its assigned IP
   or `http://yankivo.local` on the trusted LAN.
2. In the STT, LLM and TTS test panels, save the service base URL (ending in `/v1`), model,
   Authorization and other required fields. For wake-driven use, a valid STT record is required;
   the shared flow subsequently uses saved LLM and TTS test settings. Configure the LLM base URL
   for OpenClaw; optional JSON extras may include its top-level `user` session key. Saving the full
   main `#settings` form enables the separate schema-4 `appcfg` product turn path. Panel saves do
   not fill `appcfg`, so the complete main configuration also needs its own accepted save.
3. Say **“Hi, Jason”**. A short cue confirms an accepted wake; speak the request. Recording ends
   after silence (or with the panel's stop button), then STT → LLM → TTS runs automatically. A
   heartbeat prompt can play while the request is processed. The microphone and wake listener stay
   disabled throughout response playback. After successful physical playback teardown, the next
   capture opens immediately. Speaking during the shared 6000 ms no-speech window repeats the
   same chain without another wake/chime; no speech closes the conversation locally. Stop ends
   the follow-up session; speech capture closes after the separate `silence_ms` when appropriate.
4. The STT panel's device-record button exercises the same capture and downstream chain without
   speaking the wake phrase. `POST /api/turn` is an additional development trigger for a complete
   schema-4 product configuration. Portal backup/restore is plaintext JSON and contains service
   secrets; store it only in a trusted location.

Normal use needs no USB serial connection, browser tab, Python bridge or custom companion server.
Configuration and status are available through the device portal; serial diagnostics are optional.

## Deployed product architecture

```text
HAT microphone ──I2S──> ESP32 firmware
                          ├── ESP-SR WakeNet9s: “Hi, Jason”
                          ├── HTTP(S): configured STT (/v1/audio/transcriptions)
                          ├── HTTP(S): OpenClaw channel (/v1/chat/completions, non-streaming)
                          └── HTTP(S): configured TTS (/v1/audio/speech, WAV)
HAT speaker <────I2S──────────────┘
```

The firmware orchestrates STT → OpenClaw Chat Completions → TTS over the configured LLM base URL.
OpenClaw is an external service; the integration is an HTTP client, **not a bundled OpenClaw
Gateway, plugin runtime, Protocol A relay or custom backend**. Its optional configured `user`
value is available through saved JSON extras when an OpenClaw deployment uses a stable session key.
Real provider/model/voice/agent identifiers and credentials must not be published in reports.

This repository does not bundle STT/TTS models or OpenClaw itself. Those are existing services.
Phase 1 isolates microphone and speaker paths first, has no AEC/barge-in, and runs half-duplex on
one tested route and command. A Python host tool is only an operator-side test/analysis utility,
not part of the deployed system.

## Current implementation and retained development diagnostics

- `firmware/` contains the working ESP-IDF v5.4.1 product configuration, setup portal, Wi-Fi
  management, Voice HAT capture/playback, WakeNet9s listener and STT/LLM/TTS orchestration. It also
  carries host-tested helpers (including FIR/VAD/audio-ring code) that are **not part of the
  production conversion path**. Host coverage, real-provider runs and the operator's physical
  acceptance are reported separately so the exact evidence remains reproducible.
- The product build is RAM-trimmed for this board: Bluetooth, IPv6, WPA3/OWE/Enterprise Wi-Fi and
  mDNS console/browse code are disabled, Wi-Fi/lwIP buffers and task stacks are reduced, and the
  setup AP DNS record is IPv4-only. The TTS test-panel streaming path still needs the larger
  16384-byte lwIP TCP window/send buffer and 16 dynamic RX buffers.
- Text that reaches the model is prepared on the device. The VoxCPM2 usage guide is the reference:
  only punctuation is a prosody cue, a parenthesized prefix is a voice/style instruction and braces
  select phonemes, so control delimiters, invisible format characters, Markdown markers, symbols,
  pictographs and emoji are removed from both the STT transcript and the TTS text. TTS text
  additionally loses Markdown structure and writes numbers as Turkish words
  (`1.234,56` → "bin iki yüz otuz dört virgül elli altı").
- The TTS test panel speaks long text in ~180-character sentence pieces and concatenates the PCM
  behind one streaming WAV header. Measured on device: a 917-character text now returns 63.4 s of
  audio, where the same text used to come back as the last 4.6 s only.
- The Voice HAT playback decoder accepts PCM16 mono/stereo WAV from 8-96 kHz. 16/24/48 kHz keep
  integer repetition; other rates (the configured piper voice answers at 22.05 kHz) are converted
  to the 48 kHz I2S rate with a Q32 phase accumulator and linear interpolation. Teardown pads the
  last partial DMA block with silence so the end marker always starts on a descriptor boundary.
- `tools/h1_bridge.py` collects a bounded 100 ms raw microphone capture over 1.5 Mbaud UART;
  capture completes before transfer. It does not carry continuous raw I2S.
- `TONE 3` exercises a low-level 1 kHz, three-second speaker test with bounded DMA silence
  sequencing and software-safe amplifier requests.
- Any compile or host self-test is labeled separately from `SERIAL-HIL` and `ACOUSTIC` evidence.
  A CRC-valid log is not a working microphone, and a DMA counter is not audible speaker proof.

## Security and physical-access boundary (Phase 1)

Physical access to the boards, debugger, flash or reset controls is a **full-compromise boundary**.
NVS/flash contents, including Wi-Fi and upstream secrets, are treated as extractable and modifiable;
there is no NVS/flash encryption or secure-element mitigation in Phase 1. **This plaintext-NVS
credential exposure is the sole remaining product follow-up.** Do not provision a device that an
untrusted person can access.

The local portal is open, unauthenticated HTTP, including after setup. Portal authentication and
CSRF protection are accepted out-of-scope risks, not implemented safeguards. **LAN-only deployment
is a scope assumption, not a network access control**: use a trusted isolated test LAN, and never
forward portal ports or remote administration to an untrusted network or the internet.

Startup/retry AP and LAN HTTP can expose exchanged configuration traffic to nearby or local-network
attackers. Factory reset erases device-held settings but does not revoke credentials at providers;
rotate/revoke them separately if compromise is possible. Physical GPIO rewiring can also defeat the
speaker-control software requests. Logs and evidence must exclude credentials, transcripts and
provider responses, but this does not mitigate physical extraction or LAN traffic exposure.

## Repository layout

- `firmware/` — ESP-IDF product source, retained H1 diagnostics and target board configuration
- `hardware/` — NodeMCU/Voice HAT V1 pin mapping, power choices, and BTL constraints
- `hardware/references/` — operator-supplied generic pinout illustrations, checksums and use limits
- `openclaw/` — working `/v1/chat/completions` channel integration notes; OpenClaw is external
- `docs/` — requirements v1.4, architecture, protocol, H1 diagnostics, test plan, and traceability
- `tools/` — operator-side diagnostic collection and validation only
- `assets/brand/` — logo and icon source files

## Start here

Read [final product acceptance](docs/product-acceptance.md) for current status and
[requirements v1.4](docs/requirements-v1.4.md) plus the [implementation supplement](docs/requirements-v1.4-supplement.md)
for implementation decisions. See [OpenClaw integration](openclaw/README.md) for the deployed
channel. The [test plan](docs/test-plan.md) preserves original procedures and evidence definitions.
Read
[hardware wiring](hardware/README.md) before powering the board: use only one approved power path
and never ground the BTL speaker negative terminal. [H1 diagnostic framing](docs/h1-serial-diagnostics.md)
describes the actual bounded records and their counter limitations. These diagnostic records are
historical; the working product flows and their operator-confirmed status are summarized above.

## License and contributions

MIT, copyright Macit Giray Gökırmak, 2026. See `LICENSE`. Third-party components, model provenance
and notices are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Contributions must distinguish
architecture from executed measurements and must not submit credentials, real speech recordings or
unsubstantiated hardware-success claims.

## Historical implementation and evidence log

The following dated entries preserve the development sequence. Their `NOT EXECUTED`, `BLOCKED`,
`incomplete` and `NOT MEASURED` clauses apply only to the named historical increment and test scope;
they are superseded by the current product status above where those matters have since been
operator-confirmed. Do not use these entries as the current device-summary page.

### Device-side STT -> LLM -> TTS -> Voice HAT chain (2026-12-18)

- When the STT panel's device recording finishes, the unchanged transcript is sent to the saved LLM
  test settings (model, headers, extra fields) and the answer is sent to the saved TTS test
  settings; the streamed WAV is decoded incrementally straight into the Voice HAT speaker. The
  panel polls `/api/stt-test/record/status` and shows `pipeline`/`done`/`error` with `stage`, the
  transcript, the answer and WAV byte/sample counts. A second record, a manual Voice HAT playback
  or WakeNet capture is refused (`busy`) while the chain runs; WakeNet is re-enabled when it ends.
- Streaming TTS writes `0xFFFFFFFF` for the RIFF and data sizes. The whole-buffer parser still
  rejects such files, but the incremental decoder (`ykv_wav_stream_init_unknown`) accepts the data
  chunk up to EOF and requires a whole sample frame and at least one PCM byte at finish.
- Frame-backed evidence: host `ctest` 9/9 PASS (new `test_wav_stream_unknown_size`); firmware
  builds and flashes. Device with real STT panel capture, a temporary local mock LLM and the real
  TTS service: transcript `Abone olmayı unutmayın.` -> LLM 200 -> TTS 200 -> Voice HAT
  `TTS-PLAY: ms=3874 dma_ovf=0 result=0`, `PIPE: done llm=200 tts=200 bytes=171564 samples=186687`.
  When the real LLM service answered 409, both the chain and the manual LLM test reported
  `upstream_status` 409. The temporary mock endpoint was removed and the stored LLM URL restored.
- 2026-12-18 limits: audio had not been independently listened to, and a real spoken end-to-end
  turn with the real LLM had not yet run (**historical NOT EXECUTED**). The chain used saved test
  settings (`llmtest`/`ttstest`), not the then-staged product `appcfg`. The operator later
  confirmed real end-to-end use; that confirmation supersedes these historical non-execution notes.

- **System prompt on every LLM request (2026-12-18).** The LLM test panel keeps its
  `İstek metni` box as the user message and also has a `Sistem istemi (system rolü; boşsa
  gönderilmez)` textarea (`#llm-system`, no `maxlength`). The value is stored in the `llmtest`
  NVS record under `system_prompt`, returned by `GET /api/llm-test/config` (it is not a secret)
  and validated as strict UTF-8 with only TAB/LF/CR as C0 controls (DEL rejected). There is no
  fixed character cap: persistence is bounded only by the `llmtest` 24 KiB JSON/NVS budget in the
  dedicated `nvs_test` partition and prompt request bodies by the 24 KiB HTTP/body budget plus
  available heap. When
  non-empty it is sent as the leading `{"role":"system","content":...}` message in every LLM
  request: the panel request, the device STT->LLM->TTS pipeline (user content stays the unchanged
  STT transcript) and the product `turn.c` path (`ykv_direct_chat`); an empty value sends no
  system message. Host `ctest` 10/10 PASS (system prompt apply/round-trip/encode/public/reject,
  exact request-body order, panel HTML ids). Device checks (firmware `b1a2179-dirty`, real LLM):
  saving the prompt returned `saved:true` and GET echoed it; a panel request returned HTTP 200
  with `[SYS]` at the start of the answer, proving the system message reached the model; the
  prompt was then cleared and GET returned `"system_prompt":""`. Limits: the pipeline was not
  re-recorded with a new prompt (the same `ykv_llm_test_chat` path already ran with LLM 200/TTS
  200); ACOUSTIC remains **NOT EXECUTED**.

- **Budget-derived text limits; schema 4 (2026-12-18).** All arbitrary character limits were
  removed from the portal and firmware paths: the `#lmax`/`#tmax` controls and
  `tts.max_chars`/`llm.max_chars` fields are gone, `#llm-system`/`#llm-input`/`#tts-input` have no
  `maxlength`, and answer, transcript, TTS input, system prompt and pipeline/status text are not
  capped by fixed character counts. Limits now derive only from memory/NVS/HTTP budgets: one
  `llmtest`/`ttstest`/`stttest` record fits the 24 KiB JSON budget in the dedicated 64-page
  `nvs_test` partition (`testcfg` namespace; factory reset erases it, old `appcfg` test records are
  not migrated), prompt/config POST bodies are limited to 24 KiB by the HTTP/heap budget,
  responses by `YKV_HTTP_RESPONSE_MAX` (16 KiB),
  STT/TTS requests are sized dynamically from the heap, and TTS input is spoken in
  sentence/word-boundary ~180-scalar provider pieces with no piece-count cap. `appcfg` is schema 4;
  older/unknown schemas never load, are never migrated and their secrets are never reused. An
  authorized first-setup provisioning save replaces an incompatible-schema `appcfg` namespace
  with a fresh schema-4 generation 1 so an upgraded device can still join Wi-Fi; corrupt
  current-schema records still fail closed rather than being overwritten.

- **Service settings inside their test panels, dedupe review, schema-4 provisioning and device verification (2026-12-19).**
  The rejected `475418e` shared `#services` layout and the later standalone `.service-settings`
  fieldsets are gone. STT configuration fields (`surl`/`smodel`/`sauth`/`sconfigured`/`slang`/
  `stimeout`/`smax`) live permanently inside `#stt-test`, LLM fields (`lurl`/`lmodel`/`lauth`/
  `lconfigured`/`ltimeout`) inside `#llm-test`, and TTS fields (`turl`/`tmodel`/`tauth`/
  `tconfigured`/`voice`/`ttimeout`/`speed`) inside `#tts-test`; there is no combined
  `Hizmet ayarları (STT, LLM, TTS)` heading/container and no duplicated field. The fields keep
  `form="settings"` association so they still submit with `#save`, while the three test panels
  start `hidden disabled` in raw markup; `setServices()` toggles all three panels and `load()`
  enables them when `wifi_ready&&connected` so a staged Wi-Fi-only record (`complete:false`) can
  be completed after STA verification. Only the single bottom `#stt-test` panel carries the
  test-only `stt-silence` service setting (600 ms default, 300–2000 ms) plus the test-only
  `stt-record`/`stt-device-record` buttons. The 2026-12-19 dedupe commits (`014097b` and the
  final panel review) removed the duplicate test-only `llm-url`/`llm-model`, `tts-url`/`tts-model`,
  `stt-url`/`stt-model`, `llm-timeout`, `tts-voice`, `tts-timeout`, `stt-language`,
  `stt-timeout` and the `Temel URL (/v1 ile bitmeli)` label: each panel now has exactly one
  settings-backed `Temel URL` control (`lurl`/`turl`/`surl`), one `Model` control
  (`lmodel`/`tmodel`/`smodel`), one numeric timeout control (`ltimeout`/`ttimeout`/`stimeout`,
  default 30 s) with no HTML min/max attributes, one dedicated Authorization line field
  (`lauth`/`tauth`/`sauth`), and one `slang` language or `voice` voice field where applicable.
  Panel POST and stored-record timeout validation accept any positive integer seconds value in
  the stored 16-bit field (1–65535 s, default 30 s); the portal neither clamps nor rewrites a
  loaded timeout value. Schema-4 `appcfg` uses the same 1–65535 s numeric contract for
  `stt`/`llm`/`tts.timeout_s`. Panel loaders only fill empty retained URL/model/language/voice fields unless a test
  record exists; clearing a test config restores the matching `appcfg` values when available,
  otherwise defaults (`30`, `tr`, empty), and reloads the deleted test record.
  Authorization is entered only through the dedicated `lauth`/`tauth`/`sauth` full
  `Authorization: <value>` line; custom-header rows exclude `Authorization` and reject it
  client-side. The panel checkbox reflects the matching test-record Authorization header, save
  handlers submit the full line or retain an existing test auth header with an empty value, and
  successful saves clear the dedicated password input. Panel save buttons write only
  `llmtest`/`ttstest`/`stttest`; the main `#save` writes the complete schema-4 `appcfg` for
  product STT→LLM→TTS and `turn.c`. Host regression assertions in
  `tools/host-test/test_provisioning.c` and `test_llm_test_config.c` enforce per-test-panel field
  ownership, unique service fields, single URL/model/timeout/Authorization/language/voice
  controls, no shared/combined container, `form="settings"` association, raw hidden/disabled
  markup, `#save` before the single bottom `#stt-test`, `wifi_ready&&connected` activation,
  Authorization dedupe, timeout split, STT 0.6 s status text and the panel-save footer note.
  `portal.html` is strict UTF-8 (49,988 bytes, sha256
  `969a210a8720213556556880f67f485748f5b6c65e4349a8820caf9ec693cf81`, zero `maxlength`); the
  embedded build/device gzip asset is 12,962 bytes (sha256
  `29d37adf524057c0639ee7dc61523eec1bad313133b833acc0479bb5f1be32da`) and serves byte-equal.
  Host `ctest` 10/10 PASS (HOST-UNIT, unsanitized MinGW GCC 16.2.0 build; MinGW reported
  `YKV_SANITIZER_RUNTIME_WORKS - Failed`, so no ASan/UBSan claim). A mocked-fetch headless-Chrome
  DOM check passed 52/52 assertions (HOST-UNIT/DOM only). Firmware rebuilt to `yankivo.bin`
  `0xfb720` (1,029,920 bytes, sha256
  `bd60797757577efa67bf3c279b63c3e2c97c3fd86ff693cb0c0115a243be06c5`, 44% app slot free),
  project version `332c19f-dirty`, and flashed to COM7. Earlier SERIAL-HIL first-setup boot
  (image `0xfb6e0`, after the authorized save to `corpse`; host stayed on `bride`, never joined
  `yankivo-setup`) logged `Verified Wi-Fi configuration generation 1; STA-only boot`, `Free heap:
  168384; largest: 110592; config generation: 1`, `STA ready: 192.168.2.117; portal
  http://192.168.2.117`, `Portal mDNS: http://yankivo.local`. Current `332c19f-dirty` post-flash
  boot answered over LAN. NETWORK-HIL partial: `GET /api/diagnostics` returned 200
  (`firmware_version:"332c19f-dirty"`, `generation:1`, `sta_connected:true`, `ap_active:false`,
  `ip:"192.168.2.117"`, `join_state:"connected"`, `last_error:""`,
  `free_heap:162548-162856`, `portal_asset_bytes:12962`, RSSI -66 dBm); `GET /api/config`
  returned 200 (`schema:4`, `wifi.ssid:"corpse"`, `password_configured:true`, `wifi_ready:true`,
  `complete:false`, no secrets, ten missing STT/LLM/TTS fields, timeouts 30); each
  test-config GET returned 200 schema 1 with empty endpoint/model, `language:"tr"`,
  `system_prompt:""`, `timeout_s:30`, `silence_ms:600`, `headers:[]`, `extras:[]` and
  `configured:false`. Live COM7 POST/GET/update/DELETE checks for LLM/TTS/STT test configs all
  returned 200 (HTTP `http://192.168.2.10:2099/v1` saved; trailing slash returned 400
  `invalid_base_url`; update applied `auto2`/45 s; DELETE cleared to `configured:false`) with no
  reset or panic after heap-allocating the test-record scratch/load objects off the 12 KiB HTTP
  task stack. The device `/` gzip body is 12,962 bytes (sha256
  `29d37adf524057c0639ee7dc61523eec1bad313133b833acc0479bb5f1be32da`), decompresses byte-equal to
  `portal.html` (sha256
  `969a210a8720213556556880f67f485748f5b6c65e4349a8820caf9ec693cf81`) and is served as
  `text/html`. Live-device headless Chrome DOM check passed 31/31 checks on the prior asset and showed the status
  `Wi‑Fi bağlı. Şimdi STT, LLM ve TTS ayarlarını tamamlayın.`, `#save` before the single bottom
  `#stt-test`, no `id="services"`/`.service-settings` and no combined heading, each service's
  fields inside its own test panel and unique, one timeout/Authorization/URL/model label and
  control per panel, one STT language, one TTS voice, the default silence status text, no old
  duplicate controls and zero `maxlength`. **Limits and review findings at that dated increment:** `appcfg`
  remains staged Wi-Fi-only (`complete:false`, service endpoints empty); full-service save,
  captive OS prompts, BOOT30, mDNS collision and power-loss wrap are NOT MEASURED; no pipeline
  was re-recorded on this image; ACOUSTIC remains **NOT EXECUTED**. The test-record backend API
  still accepts an `Authorization` name inside its historical `headers` array for direct API
  callers (the UI enforces the dedicated field and duplicate names are rejected case-insensitively),
  test-record GET returns header names/booleans rather than `appcfg`'s `headers_configured` only
  view, and panel saves do not update `appcfg`; these are documented boundaries/findings rather
  than product-config closure.

- **Portal optional-field and HTTP base URL fix (2026-12-19).** The main `#settings` form is
  `novalidate` and no portal input/select/checkbox carries `required`; `reportValidity()` is gone,
  so Wi-Fi and STT/LLM/TTS fields never trigger browser mandatory warnings and an LLM panel save
  only posts its own fields. Provider base URLs accept both `http://` and `https://` (host DNS/IPv4,
  optional port, exact `/v1`, no trailing slash/query/fragment/userinfo) regardless of the legacy
  `wifi.allow_insecure_http` NVS value; that field is retained in schema-4/NVS for compatibility
  but is no longer displayed or edited by the portal. The test-config parse/load objects are
  heap-owned to stay off the 12 KiB HTTP task stack, fixing the post-save `SW_CPU_RESET` panic
  observed while loading `llmtest`/`ttstest`/`stttest`. Host `ctest` 10/10 PASS (HOST-UNIT,
  unsanitized MinGW GCC 16.2.0) and live COM7 HTTP save/get/update/delete verification are
  recorded in `docs/requirements-traceability.md`; backend completeness/required schema checks
  are unchanged.

- **Long-prompt heap-budget fix (2026-12-20).** After the 24 KiB dedicated test-record partition
  fix, saving the 18,606-character prompt still returned `400 {"error":"memory"}`. The board's
  largest free block is ~110,592 bytes; the save path simultaneously held two config structs, the
  POST body, the previous prompt, the parsed cJSON tree/prompt copy and a growing cJSON print
  buffer, exhausting the largest free block around a 17.1–17.5 KiB prompt. The fix removes
  redundant JSON trees and prompt copies rather than adding a character limit: bounded length-based
  in-place JSON parsing with trailing-whitespace/embedded-NUL/duplicate-top-level-field checks,
  scratch configs that exclude the prompt, ownership transfer of the new prompt out of the cJSON
  tree, allocation-free public/stored config and LLM/TTS request writers, direct parse of NVS
  records into the caller's config, NUL-terminated request bodies, and early release of the
  previous config. Prompt/config persistence remains bounded only by the 24 KiB JSON/NVS budget
  and 24 KiB POST-body budget. Host tests wrap `malloc`/`calloc`/`realloc`/`free` to enforce the
  same 110,592-byte ceiling while exercising the 18,606-character save/apply/public JSON, stored
  JSON, LLM/TTS request writers, prompt parsing and NVS save/load, plus malformed/escaped/duplicate
  inputs and Authorization retention; fresh host `ctest` is 10/10 PASS (HOST-UNIT, unsanitized
  MinGW GCC 16.2.0, `-DYKV_HOST_SANITIZERS=OFF`). Firmware rebuilt to `yankivo.bin` `0xf67f0`
  (1,009,648 bytes, sha256
  `90044bf85a4f257f231f9917d8d62f804ecbc32da9dc3ed1098a77b519eda6b0`, 38% app-slot free) and
  full-layout flashed over COM7. Live `82e1703-dirty` verification: an 18,606-character UTF-8
  prompt containing Turkish text, quotes, backslash, newline and tab saved with
  `200 {"saved":true}`, GET returned identical UTF-8 bytes, `POST /api/llm-test/request`
  `{"input":"ping"}` returned `200 {"ok":true,"status":200,"response":"Pong."}`, an embedded-NUL
  input was rejected `400 {"error":"invalid_input","field":"input"}`, the `P*18606` prompt was
  restored and re-requested 200, and diagnostics showed `generation:1`, `sta_connected:true`, no
  reset/panic. The earlier request `401`/`502` was isolated to an invalid/unusable stored upstream
  token; no request-path code change was needed and the live request succeeded with the valid
  stored Authorization. Host results are allocation-budget software evidence only; actual device
  heap headroom/soak remains NOT MEASURED.

- **HTTP 409 from the real OpenClaw channel (2026-12-18).** A device-configured `user` extra
  maps the shared wake/test-record requests to one external OpenClaw session identifier.
  When that session is archived, `/v1/chat/completions` answers 409 and the chain reports
  `upstream_status` 409 at stage `llm`. Fix: Control UI -> Sessions -> All -> session menu ->
  "Restore session". After restoring, a real device capture ran the full chain: transcript
  `Ev şu an kaç derece?` -> LLM 200 (216 chars) -> TTS 200 -> Voice HAT 16214 ms, 692780 bytes,
  753997 samples, `result=0` (52 DMA overflows reported, audio listened to by the operator).

- **Thinking prompt while waiting (2026-12-18).** Once the Voice HAT capture has finished and the
  STT upload starts, the speaker plays the operator's `heartbeat.wav` prompt as a heartbeat:
  the whole prompt once per beat with a 20 ms taper on both edges, then a 0.60 s silent gap before
  the next beat (cycle 6,909 + 4,800 = 11,709 source frames, about 1.46 s; gap and taper are
  `YKV_THINKING_GAP_FRAMES` / `YKV_THINKING_EDGE_FRAMES` in `thinking_loop.h`). The prompt plays
  at 40% of the TTS playback level (`YKV_THINKING_VOLUME_Q16 = 40<<16/100`, applied on top of the
  fade/edge gains) because the operator asked for a quieter thinking sound. The original
  `06_hmm_oneshot.wav` seamless loop was replaced by the heartbeat prompt+gap after the operator
  reported it as uncomfortable; `heartbeat.wav` (44.1 kHz stereo, 0.86 s) was converted once to
  8 kHz mono S16 PCM in flash (6,909 frames, 13,818 bytes, 0.86 s; channel average, 63-tap 3.4 kHz
  low-pass, linear resample, natural decay kept). The task renders 10 ms blocks (80 source frames,
  6 repeats, 3,840 bytes) into the normal 48 kHz stereo I2S path, with a 0.5 s fade-in when it
  starts and a 0.25 s fade-out when `ykv_thinking_stop()` is called. The prompt
  starts in the capture worker after its I2S release, before the STT request leaves, so it plays
  in parallel with STT and LLM; `pipeline_tts_start` stops it (and waits for the audio session to
  be released) before TTS playback begins, and `pipeline_fail` and every STT error/abort path also
  stop it. The thinking task is the sole owner of the playback session (`audio_playback_start`,
  `_write`, `_finish` all run in that task; the earlier split start/finish across tasks violated
  FreeRTOS mutex ownership and caused a heap-corruption reset — fixed). Status JSON adds
  `thinking` and `think_level` (0..100, 0 during the silent gap) to `transcribing` and `pipeline`;
  the panel appends the thinking-sound note. Host `ctest` 9/9 PASS (`test_thinking_loop_render`
  covers the heartbeat cycle, gap silence, cycle wrap, edge taper and the 40% master volume).
  Device SERIAL-HIL runs with `heartbeat.wav` and the 40% volume (firmware `6591a3a-dirty`, real
  STT/LLM/TTS): `THINK: start frames=6909 cycle=11709 setup_ms=17`, `THINK: ms=12031 beats=8
  stack=1336 result=0`, then `TTS-PLAY: ms=4693 dma_ovf=0 result=0`, `PIPE: done llm=200 tts=200`
  with no reset (two clean runs; an earlier THINK start on `e7fab0a-dirty` was followed by a
  device boot, most likely a brown-out or capture-arena allocation failure on the weak USB/board
  supply — `Audio capture arena unavailable`, 69,440 bytes captured — not reproduced in the two
  runs afterward). Limits: the heartbeat rhythm, the “slightly mechanical” character reported by
  the operator and the 40% level were not listened to by the agent (historical ACOUSTIC
  **NOT EXECUTED** for the assistant-side listening check). The end user's subsequent physical
  listening and complete-product acceptance are recorded above.

- **HTTPS chain with the saved 18,606-character prompt, heap telemetry and record-path fix
  (2026-12-20).** Two consecutive live device runs with a real HTTPS LLM endpoint (temporary
  public TLS tunnel, `model:"auto"`), real HTTPS TTS endpoint (`openbmb/VoxCPM2`) and local HTTP
  STT completed `capturing -> transcribing -> pipeline(llm 200) -> pipeline(tts 200) -> done`.
  Serial evidence: run 1 `PIPE: done llm=200 tts=200 bytes=261164 samples=130560` (STT capture
  `ms=2770 captured=88640 speech=1`), run 2 `PIPE: done llm=200 tts=200 bytes=629804
  samples=314880` (capture `ms=2690 captured=86080 speech=1`); both preserved the 18,606-character
  saved prompt (`sha256` prefix `52bdc7d2d4c8b7b3`) and logged sanitized `PIPE: heap`/`STT-REC:
  heap` stage telemetry without transcript, answer or credential contents. Run 1 TTS reported
  `dma_ovf=0 result=0`, run 2 `dma_ovf=1 result=0`. Record-path hardening: overlapping starts are
  refused while `s_record_worker_busy`, active status readers protect their heap pointers from a
  new start, STT uses the shared 8 KiB response cap (`YKV_STT_RESPONSE_MAX`), shrunk transcripts
  are wiped by their live capacity, and the capture path reuses the audio session RX block. Three
  follow-up silent captures ended `no_speech` with `409 busy` on overlap and no panic/reset/memory
  error. Host `ctest` 10/10 PASS (unsanitized MinGW GCC 16.2.0, `-DYKV_HOST_SANITIZERS=OFF`);
  firmware `yankivo.bin` `0xf7630` (1,013,296 bytes, sha256
  `B7889ACB191BB90D5BA5ABA32D826C6FB9B6F1369114C49F2628C66DE76749DC`, 38% app-slot free) was
  full-layout flashed over COM7. Limits: host 1 kHz WAV stimulus via `winmm`, no acoustic
  listening/intelligibility check (ACOUSTIC **NOT EXECUTED**), STT upstream was plain HTTP, and no
  long soak was run.
