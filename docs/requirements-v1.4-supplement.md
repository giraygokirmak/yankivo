# Phase 1 implementation supplement — 2026-11-26 operator decisions

This document supplements [requirements v1.4](requirements-v1.4.md) where it conflicts.
Historical test requirements and evidence are not rewritten into passes.

## Final physical acceptance — 2026-12-25

**The end user accepted the real device as a working end-to-end product.** The accepted source
baseline is `da5d51d`. Product runtime, real upstream STT -> turn -> LLM -> TTS, OpenClaw
`/v1/chat/completions`, physical WakeNet9s “Hi, Jason” detection (historical; superseded by WakeNet10 “Alexa”), capture/acoustic listening,
credential/config persistence and backup/restore are **COMPLETE / ACCEPTED** by end-user physical
testing. There is no outstanding implementation task in those scopes. The sole follow-up named by
the operator is the unencrypted plaintext storage of credentials in NVS.

See [the final acceptance record](product-acceptance.md). Everything below the dated headings is
the preserved development history of the particular increment, not the current device summary.
The 2026-12-25 acceptance supersedes obsolete claims of no active OpenClaw integration, absent
product runtime/credentials, unexecuted real-provider/audio/wake acceptance or an unsettled wake
model choice. It does not retroactively replace the original evidence in those dated reports or
invent missing numeric measurements.

## Scope and architecture

- One firmware chain: wake or development trigger → bounded record → direct STT → non-streaming
  OpenClaw `/v1/chat/completions` LLM request → direct TTS WAV → I2S playback → idle. OpenClaw is
  the working external LLM channel, using configured model/message/`user` fields, not a repository
  backend. There is no Yankivo service, bundled gateway/agent runtime, device tool execution,
  database or companion application. This supersedes the old blanket exclusion of OpenClaw, not
  the non-streaming client contract. The prior `oc.*` agent/session-header contract stays retired.
- Production capture uses the shared 36-tap Q15 symmetric FIR + 3:1 decimator
  (`audio_dsp_convert_slot_s32`), called once per 10 ms block with one 288-byte converter per
  capture session. Only the selected slot is filtered; no L+R sum, input copy, temporary buffer,
  or allocation is used. Input is signed PCM16 in bits 31:16 (`pcm16 << 16`), clipped to
  +/-2147418112, with the documented rounded `/2^31` single-slot scale; legacy stereo host API
  remains a thin wrapper using `/2^32`. Fixed duration is bounded; unrecognised or blank speech
  ends quietly. VAD/ring helpers and wake/playback behavior are unchanged.
- TTS accepts PCM16 mono/stereo WAV from 8-96 kHz. RIFF/fmt/data lengths are validated before
  any amplifier request; 16/24/48 kHz use integer repetition to 48 kHz, other rates (for example
  the 22.05 kHz of the configured piper voice) use bounded linear interpolation on a Q32 phase
  accumulator. (The 2026-12-18 revision lifts the earlier 16/24/48 kHz-only limit: the test
  panel's "Voice HAT'ten oynat" button rejected a piper WAV as `transfer_failed`.) No compressed
  formats, streamed LLM event, answer text logging or live microphone-to-speaker loop.
- Initial physical listening was the operator's exact report: **"ses kaydımı doğru ve temiz
  dinledim"**. On 2026-12-25 the end user subsequently confirmed physical wake detection and
  acceptance of the entire spoken-response chain. This remains attributed acceptance, not a
  retroactive PASS for older negative diagnostics or an invented numeric quality measurement.

## Configuration, transport and portal

- appcfg schema **4**. Device-local records store schema/version, generation, byte count, CRC-32
  and completeness. NVS plaintext is explicitly accepted. CRC detects accidental damage only;
  it is not encryption or authentication.
- Services have independent base URL, model, positive integer timeout (1-65535 s, default 30 s;
  numeric panel inputs have no HTML min/max limits) and full
  **`Authorization: value`** input; test records (`llmtest`/`ttstest`/`stttest`) keep their
  historical JSON header arrays, with the UI entering Authorization only through the dedicated
  field and rejecting it in custom-header rows.
  Base schemes are `https://` or `http://` regardless of the legacy
  `wifi.allow_insecure_http` value (operator correction, 2026-12-19: HTTP service URLs must save
  without requiring or displaying a separate permission checkbox; the legacy field stays in
  schema-4/NVS as an ignored compatibility value). Hosts are DNS/IPv4 with optional port; path
  exactly `/v1`, no userinfo/query/fragment/control/percent tricks.
- HTTP upstream is a development choice, not TLS bypass. Official ESP-IDF HTTPS uses
  `esp_crt_bundle_attach` certificate validation; certificate-verification skipping is forbidden.
  Actual provider CA-chain verification remains a device/upstream test, not a host-test claim.
- The 192044-byte product record/WAV arena and 192-KiB TTS response are compile-time limits. HTTP
  response bodies are bounded, not unbounded streams; only the validated WAV-to-I2S conversion is
  blocked. Memory feasibility is measured on firmware build/device, never assumed from host tests.
- Empty/missing replacement service values retain old secrets; empty Wi-Fi password retains and only
  JSON `null` selects open Wi-Fi. GET exposes presence booleans only, never a secret or masked replica.
- **Operator correction (2026-12-19): no portal field or checkbox is browser-required.** The main
  `#settings` form uses `novalidate`, all `required` attributes were removed (including Wi-Fi and
  STT/LLM/TTS panel fields), and the submit handler no longer calls `reportValidity()`. Each test
  panel save button posts only its own service record. The backend schema/completeness contract
  (`appcfg` fields needed for product runtime, test-record endpoint/model/voice/language) is
  unchanged and still returns named validation errors; browser-side mandatory bubbles no longer
  intercept saves.
- Local portal is unauthenticated plain HTTP with embedded HTML only. Other reachable network users
  can read public settings/change device configuration and observe submitted portal credentials. Use
  only a trusted isolated test LAN. Validated settings are written `submitted` → pending meta → active
  → final commit marker. Boot never selects an unmatched pending config; faults are reported as such.
- First setup opens `yankivo-setup`; an initial unsuccessful join retains a recovery AP. A later
  runtime Wi-Fi outage retries with capped exponential backoff and does not automatically reopen it.
  mDNS uses the configured label and serial/IP fallback. Captive DNS and collision handling are test
  items, not claims in this build.
  - **Implementation update (2026-12-16):** first setup is staged (Wi-Fi-only `POST /api/wifi`
    record, then full `POST /api/config` after join verification); unverified generations boot
    APSTA and persist a separate CRC-protected `appcfg/attempt` marker on `GOT_IP`; the setup AP
    runs a UDP/53 capture responder and captive probe redirects; `/api/wifi/scan` and
    `/api/diagnostics` are implemented. These are host-unit verified code changes only; device
    captive-portal, join, recovery and diagnostics acceptance remains **NOT EXECUTED**.

## Wake word and acceptance state

- Historical plain-ESP32 selection: ready ESP-SR WakeNet9s **`wn9s_hijason`, phrase “Hi, Jason”**.
  Current target selection (2026-12-30) is WakeNet10 **`wn10_alexa`, phrase “Alexa”**, packaged into the embedded `srmodels.bin` for ESP32-S3 N16R8; see [requirements-traceability.md](requirements-traceability.md). AEC/NS/VAD/AGC are off, wake detection only and mono interleaved PCM.
  Component/model provenance and upstream notices are in [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).
- **Implementation update (2026-12-21), now physically accepted (historical WakeNet9s build):** WakeNet9s “Hi, Jason” detection
  starts the same device recording flow as the STT panel Voice HAT record button
  (`/api/stt-test/record/start`) when `wifi_ready` and audio are available. The shared saved-record
  chain can also operate while the separate product `appcfg` is staged (`complete:false`); this
  flag never means that wake/panel functionality is absent. The existing STT → OpenClaw LLM → TTS
  → Voice HAT chain then runs unchanged. Continuous listening runs only while the STA is connected,
  SNTP time is synchronized, no turn/wake recording/chain/manual playback/backup-restore is active,
  and a valid `stttest` record is stored; it is disabled during those operations and re-enabled when
  idle. The end user subsequently completed physical detection, listening and end-to-end acceptance;
  the former “physical detection remains a device test” limitation is no longer open.
- **Wake acknowledgement cue (2026-12-21):** an accepted wake-triggered (`from_wake=true`)
  recording plays a fixed 120 ms, 48 kHz mono S16 chime (flash-resident 5,760-frame PCM rendered
  in integer-only 10 ms stereo S32 blocks) through the regular playback session after recording
  resources exist and before STT capture opens the microphone. The cue is serialized with capture
  and stays silent for panel record starts (`from_wake=false`), rejected/busy starts and manual
  playback. Host unit tests cover the renderer/block layout; device UART/HTTP runs verified the
  ordering (`TTS-PLAY` → `WAKE-TONE: blocks=12 ... result=0` → `STT-REC` → `THINK` → `PIPE: done`)
  and absence of the cue on panel starts.
- 48 kHz/10 ms RX blocks provide 16 kHz mono PCM. Because this plain ESP32 has no PSRAM and the
  ESP-SR AFE path allocates a PSRAM-only ring buffer, the wake task drives the selected WakeNet model directly (currently WakeNet10 `wn10_alexa`, historically WakeNet9s `wn9s_hijason`)
  from the Voice HAT capture callback: it accumulates 160-sample blocks into the model's runtime
  512-sample chunk and keeps the remainder across chunks. The model is created only while
  listening is eligible and destroyed synchronously on disable or detection before the shared
  portal STT recording starts. Requests cannot start during upstream processing, playback,
  backup/restore, configuration writes or STA loss.
- Host GCC/CTest and compiler builds validate software structure and mocked parsing only. Firmware
  `idf.py build` proves compilation/link/partition feasibility, not a provider, NVS power cut,
  Wi-Fi, speaker acoustic, microphone intelligibility or wake-detection acceptance test.
- Physical flashing/playback/provider calls occur only after host tests and build pass. Actual
  credentials are entered only through the operator's portal, never in source, HTML, logs or evidence.

## Implementation update (2026-12-18): device-side STT -> LLM -> TTS -> Voice HAT chain

- This narrows the earlier "no streamed LLM event" and "bounded HTTP response" notes for the test
  chain only: a completed STT panel recording now triggers, on the device, the saved `llmtest`
  settings (chat completion; answer text held in heap and bounded only by `YKV_HTTP_RESPONSE_MAX`),
  then the saved `ttstest` settings (chunked TTS stream, ~180-scalar pieces with no piece-count
  cap), decoded incrementally by `ykv_wav_stream_*` directly to I2S. The
  product turn path (`turn.c`) and the 192 KiB product TTS buffer are unchanged.
- The incremental decoder accepts streaming headers with `0xFFFFFFFF` RIFF/data sizes up to EOF
  (`ykv_wav_stream_init_unknown`); the whole-buffer parser remains strict. Headers and secrets are
  never logged; the chain logs stage, status, byte and sample counts only.
- Evidence categories stay separate: host `ctest` 10/10 PASS and the firmware build are HOST-UNIT /
  build evidence; the recorded run (real STT panel capture, temporary local mock LLM, real TTS,
  Voice HAT playback `dma_ovf=0 result=0`) is SERIAL-HIL and REAL-UPSTREAM for TTS only. Real
  spoken end-to-end with the real LLM, and any listening test (ACOUSTIC), are **NOT EXECUTED**.
- **Thinking prompt (2026-12-18).** While the device STT upload and the LLM/TTS chain run, the
  Voice HAT speaker plays the operator's `heartbeat.wav` as a heartbeat: prompt (8 kHz mono S16
  in flash, 6,909 frames = 0.86 s, 20 ms edge taper) then a 0.60 s silent gap, about 1.46 s per
  cycle, at 40% of the TTS playback level (`YKV_THINKING_VOLUME_Q16`), fade-in 0.5 s, fade-out
  0.25 s on stop before TTS playback; the status JSON reports `thinking`/`think_level`. The
  playback session is owned by one task (start/write/finish in the thinking task; an earlier
  cross-task finish corrupted the heap and reset the device). Host tests, firmware build, and
  SERIAL-HIL/REAL-UPSTREAM device runs passed without reset; the heartbeat sound itself was not
  listened to (ACOUSTIC **NOT EXECUTED**).

## Implementation update (2026-12-18): system prompt in the LLM test record

- The `llmtest` NVS record gains `system_prompt` (heap-owned, no fixed character cap; strict
  UTF-8, C0 controls only TAB/LF/CR, DEL rejected). `POST /api/llm-test/config` accepts it
  (omitting retains, `""` clears, duplicates rejected, non-string rejected), `GET` returns it
  (not a secret) and NVS encode/decode round-trips it. Persistence is bounded only by the NVS/JSON
  budget `YKV_LLM_TEST_JSON_MAX` = 24 KiB in the dedicated `nvs_test`/`testcfg` partition
  (64 NVS pages = 256 KiB; pre-update `appcfg` test records are not migrated and BOOT factory reset
  erases `nvs_test` via `nvs_flash_erase_partition`); the secret-free GET view allows
  `YKV_LLM_TEST_PUBLIC_JSON_MAX` = 24 KiB + 256 bytes, and prompt/config request bodies are
  bounded by `YKV_LLM_TEST_REQUEST_BODY_MAX` = 24 KiB (HTTP/heap budget). Outgoing LLM/TTS request
  buffers are sized dynamically per request
  (`ykv_json_llm_request_size`/`ykv_json_tts_request_size`).
- `ykv_json_write_llm_request()` now takes an optional system prompt and emits the system-role
  message before the single user message when non-empty; empty/NULL keeps the previous body
  byte-for-byte. `ykv_llm_test_chat()` (panel request and device STT->LLM->TTS pipeline) and
  `ykv_direct_chat()` (product `turn.c` path, which loads the prompt from the stored record per
  turn) use it. In the pipeline the user content remains the unchanged STT transcript.
- `portal.html` adds `#llm-system` (`Sistem istemi (system rolü; boşsa gönderilmez)`) beside the
  existing `#llm-input` request textarea, with no `maxlength`; it loads in `loadLlmTest()` and
  saves in the `#llm-save` body alongside the unchanged default `#llm-input` text.
- **Budget-derived limits; schema 4.** All arbitrary character limits were removed: the portal
  `#lmax`/`#tmax` controls and `appcfg` `tts.max_chars`/`llm.max_chars` are gone
  (`APP_CONFIG_SCHEMA_VERSION` = 4; older schemas never load or migrate, while an explicit
  first-setup provisioning save replaces an incompatible-schema `appcfg` namespace with a fresh
  schema-4 generation 1), answer and
  transcript buffers are heap-owned and bounded only by `YKV_HTTP_RESPONSE_MAX` (16 KiB), and
  JSON/STT/TTS request/response writers no longer enforce character caps. TTS provider input is
  not rewritten on-device; it is split at sentence/word boundaries (~180 Unicode scalars) with no
  piece-count cap. Provider-specific text guidance belongs in the LLM system prompt.
- Evidence: host `ctest` 10/10 PASS (HOST-UNIT, unsanitized MinGW GCC 16.2.0), firmware build
  (historically `yankivo.bin` `0xfb6b0` = 1,029,808 bytes at `014097b`) and COM7 flash. Device
  (real LLM): `POST /api/llm-test/config` with a system prompt -> `saved:true`, GET echoed it; a
  panel request returned HTTP 200 with the prompt marker at the start of the answer; clearing
  the prompt returned `"system_prompt":""` in GET. Pipeline end-to-end with the prompt was not
  re-recorded; ACOUSTIC **NOT EXECUTED**.
- **Service settings inside test panels, dedupe review and first-setup/schema-4 device evidence
  (2026-12-19; current firmware `332c19f-dirty`, `yankivo.bin` `0xfb720` = 1,029,920 bytes,
  sha256 `bd60797757577efa67bf3c279b63c3e2c97c3fd86ff693cb0c0115a243be06c5`; prior dedupe/first-setup
  images `014097b`/`0xfb6b0`, `0xfb6e0` and `de04107-dirty`/`0xfba80` are historical).** The rejected combined `#services` fieldset/legend
  `Hizmet ayarları (STT, LLM, TTS)` and the intermediate standalone `.service-settings`
  fieldsets are gone. STT fields live permanently inside `#stt-test`, LLM fields inside
  `#llm-test`, and TTS fields inside `#tts-test`, with unique IDs and no combined container;
  moved fields keep `form="settings"` and the three test panels start `hidden disabled` in raw
  markup, toggled by `setServices()` when `wifi_ready&&connected`. Dedupe `014097b` removed the
  duplicate test-only `llm-url`/`llm-model`, `tts-url`/`tts-model`, `stt-url`/`stt-model`
  controls and `Temel URL (/v1 ile bitmeli)`; the final review removed the remaining duplicate
  test-only `llm-timeout`, `tts-voice`, `tts-timeout`, `stt-language` and `stt-timeout` controls,
  leaving exactly one `Temel URL`, one `Model`, one numeric timeout (no HTML min/max limits,
  default 30 s), one
  dedicated full `Authorization: <value>` line (`lauth`/`tauth`/`sauth`), one STT language
  (`slang`) or TTS voice (`voice`), and only `stt-silence` as a test-only service setting.
  Custom-header rows reject `Authorization` client-side; panel saves submit only test records
  (`llmtest`/`ttstest`/`stttest`) while the main `#save` updates schema-4 `appcfg`, as noted in
  the portal footer. Panel/POST, stored-record and schema-4 `appcfg` timeout validation accept
  any positive integer seconds value in the stored 16-bit field (1-65535 s, default 30 s); the
  portal neither clamps nor rewrites loaded timeout values. SERIAL-HIL: prior schema-3 boot logged
  `No committed schema-4 configuration; opening setup AP`, `Incompatible appcfg schema;
  provisioning will replace it`, `Setup AP ready at http://192.168.4.1`, `config generation:
  0`; after the authorized provisioning save to `corpse`, a fresh boot logged `Verified Wi-Fi
  configuration generation 1; STA-only boot`, `Free heap: 168384; largest: 110592; config
  generation: 1`, `STA ready: 192.168.2.117; portal http://192.168.2.117`, `Portal mDNS:
  http://yankivo.local`. NETWORK-HIL partial (host stayed on `bride`, never joined
  `yankivo-setup`): current `GET /api/diagnostics` returned 200 with
  `firmware_version:"332c19f-dirty"`, `generation:1`, `sta_connected:true`, `ap_active:false`,
  `ip:"192.168.2.117"`, `join_state:"connected"`, `last_error:""`,
  `free_heap:162548-162856`, `portal_asset_bytes:12962`, RSSI -66 dBm; `GET /api/config`
  returned `schema:4`, `wifi_ready:true`, `complete:false`, no secrets; the three test-config
  GETs returned 200 schema 1 with empty endpoint/model, `language:"tr"`, `system_prompt:""`,
  `timeout_s:30`, `silence_ms:600`, `headers:[]`, `extras:[]`, `configured:false`. Live COM7
  POST/GET/update/DELETE checks for LLM/TTS/STT test records all returned 200 (HTTP
  `http://192.168.2.10:2099/v1` saved; trailing slash returned 400 `invalid_base_url`; update
  applied `auto2`/45 s; DELETE cleared to `configured:false`) with no reset or panic after the
  test-record scratch/load objects were heap-allocated off the 12 KiB HTTP task stack. A
  mocked-fetch headless-Chrome DOM check passed 52/52 assertions; live headless Chrome against
  the device passed 31/31 checks on the prior asset and showed each service's fields inside its
  matching test panel and unique, exactly one URL/model/timeout/Authorization label and control
  per panel, one STT language, one TTS voice, the default 0.6 s silence status text, the panels
  visible/enabled for the staged record, no combined heading, `#save` before the single bottom
  `#stt-test`, one `#stt-test`, no old duplicate controls and zero `maxlength`. The device `/`
  gzip is 12,962 bytes (sha256
  `29d37adf524057c0639ee7dc61523eec1bad313133b833acc0479bb5f1be32da`), decompressing byte-equal
  to `portal.html` (49,988 bytes, sha256
  `969a210a8720213556556880f67f485748f5b6c65e4349a8820caf9ec693cf81`, zero `required`,
  `#settings novalidate`, no `id="insecure"`/`allow_insecure_http` markup). Review boundaries and
  findings: the canonical `appcfg` §4.5 strict `headers_json` grammar differs from the
  implemented public `appcfg` contract (`authorization_header` line strings and
  `headers_configured` booleans); the test-record backend API still accepts `Authorization` in
  its historical `headers` array for direct API callers (duplicates rejected case-insensitively,
  empty value retains) and returns header names/extras/voice/language/prompt/timeout/silence plus
  `configured` rather than only `headers_configured`; and panel saves do not update `appcfg`.
  Timeout inputs are numeric without HTML min/max limits and accept any positive integer seconds
  value in the stored 16-bit field (1-65535 s). Limits:
  full-service save, captive prompts, BOOT30, mDNS collision and physical power-loss are NOT
  MEASURED; appcfg remains Wi-Fi-only staged (`complete:false`); ACOUSTIC **NOT EXECUTED**.
- **Long system prompt storage and save fix (2026-12-19).** An 18,606-character `system_prompt`
  previously failed with HTTP 413 `body: too_large` because the one-record test budget was 12 KiB
  in the 24 KiB shared `nvs` partition. The test records (`llmtest`/`ttstest`/`stttest`) now live
  in a dedicated `nvs_test` partition (`0x1C0000`/`0x40000`, 256 KiB = 64 NVS pages), namespace
  `testcfg`; the layout is `factory` `0x10000`/`0x190000`, `model` `0x1A0000`/`0x20000`,
  `nvs_test` `0x1C0000`/`0x40000` and requires a full-layout flash. `YKV_LLM_TEST_JSON_MAX`,
  `YKV_LLM_TEST_REQUEST_BODY_MAX` and the panel config POST ceiling are 24 KiB;
  `YKV_LLM_TEST_PUBLIC_JSON_MAX` is 24 KiB + 256 bytes and GET sizing is dynamic. There is still
  no fixed prompt character cap. Test-record scratch/load objects remain heap-owned off the
  12 KiB HTTP task stack. Host evidence: 10/10 CTest targets PASS including `llm_test_store_mock`
  (dedicated partition load/save/clear, 18,606-character round-trip, oversized rejection keeping
  the committed record, `appcfg` isolation, erase-all failure, factory-reset clear order, post-
  erase reuse) and exact-budget/18,606-character cases in `llm_test_config` and
  `llm_client_transport` (mocked 24 KiB request body). Board rebuild succeeded (`yankivo.bin`
  `0xfb810` = 1,030,160 bytes, sha256
  `04ea1b3c76da7fb5f2490faa530e380a8a55b1a95228555f304872d8e29a51b4`, 37% free in the
  `0x190000` app slot), and a full-layout COM7 flash of bootloader, partition table, app and
  `srmodels.bin` booted the new layout. Live COM7 evidence (`27fb278-dirty`): diagnostics
  `sta_connected:true`, `generation:1`, `portal_asset_bytes:12962`, `free_heap:144264-163104`;
  portal gzip 12,962 bytes and UTF-8 49,988 bytes with matching hashes, zero `required`;
  LLM/TTS/STT config saves/GET/update/delete 200 (trailing-slash rejected 400 `invalid_base_url`); an
  18,606-character `system_prompt` POST returned 200 `{"saved":true}`, GET returned
  `chars=18606 equal=True`, DELETE cleared to `configured:false`, and no reset/panic occurred.
- **Long-prompt heap refactor and live panel verification (2026-12-20).** After the dedicated
  `nvs_test` partition fix, a long prompt save still failed `400 {"error":"memory"}`: on the
  board's ~110,592-byte largest free block, the save path simultaneously held two config structs,
  the POST body, the prior prompt, the parsed cJSON tree/prompt copy and cJSON print growth,
  exhausting heap around a 17.1–17.5 KiB prompt. The refactor removes those redundant allocations
  instead of adding a prompt cap: length-bounded in-place JSON parse with trailing whitespace only
  (trailing garbage, embedded NUL, duplicate top-level fields and duplicate `schema` rejected),
  scratch configs that do not carry the prompt, prompt ownership transfer out of cJSON,
  allocation-free public/stored config and LLM/TTS request writers, direct NVS record parse into
  the caller config, NUL-terminated request bodies and early release of the prior config.
  Persistence remains bounded only by the 24 KiB `YKV_LLM_TEST_JSON_MAX` record budget and 24 KiB
  `YKV_LLM_TEST_REQUEST_BODY_MAX` POST/request budget; no character cap was added. Host evidence:
  GNU ld `--wrap` allocation accounting with a 110,592-byte live-byte ceiling covers the
  18,606-character apply/public/stored/LLM-request/TTS-request/prompt-parse and NVS save/load
  paths, Authorization retention, TTS speed formatting, malformed/escaped/duplicate/NUL inputs and
  corrupted-record rejection; fresh host `ctest` is 10/10 PASS (unsanitized MinGW GCC 16.2.0,
  `-DYKV_HOST_SANITIZERS=OFF`). Final firmware `yankivo.bin` is `0xf67f0` (1,009,648 bytes, sha256
  `90044bf85a4f257f231f9917d8d62f804ecbc32da9dc3ed1098a77b519eda6b0`, 38% app-slot free), built and
  flashed full-layout (bootloader, partition table, app, `srmodels.bin`) over COM7. Live COM7
  verification on `82e1703-dirty`: an 18,606-character UTF-8 prompt (including Turkish text,
  quotes, backslash, newline and tab) saved `200 {"saved":true}`; GET returned `200` with
  `prompt_chars=18606`, `configured:true`, `timeout_s:120`, `headers:["Authorization"]`,
  `extras:[user=string]` and byte-equal UTF-8 content; `POST /api/llm-test/request` with
  `{"input":"ping"}` returned `200 {"ok":true,"status":200,"response":"Pong."}`; `{"input":"a\0b"}`
  returned `400 {"error":"invalid_input","field":"input"}`; `P*18606` was restored and requested
  200 again; diagnostics showed `generation:1`, `sta_connected:true`, `ap_active:false`,
  `ip:"192.168.2.117"`, `portal_asset_bytes:12962`, `free_heap:154332-163100` and no reset/panic.
  The earlier request `401`/`502` was isolated to an invalid/unusable stored upstream token; no
  request-path code change was required and the live request succeeds with the valid stored
  Authorization. Limits: this is bounded live save/GET/request evidence, not full pipeline or
  acoustic acceptance; actual device heap headroom/soak remains NOT MEASURED.
- **Device STT -> LLM -> TTS -> Voice HAT HTTPS chain and record-path stabilization (2026-12-20).**
  The saved 18,606-character UTF-8 `system_prompt` (`sha256` prefix `52bdc7d2d4c8b7b3`) was used
  unchanged in live device chains. Upstreams: LLM and TTS over real HTTPS endpoints (temporary
  public TLS tunnel proxies to the local gateway, `model:"auto"` and `model:"openbmb/VoxCPM2"`)
  and STT at local `http://192.168.2.10:2100/v1` (`Systran/faster-whisper-small`, `language:"tr"`).
  The record/upload path now gates a new start on `s_record_worker_busy` (a capture error can be
  published while the upload worker is still alive), keeps all status readers from racing a
  freed transcript/answer, uses the shared 8 KiB STT response cap (`YKV_STT_RESPONSE_MAX`) and
  wipes only the live shrunk transcript allocation; the capture path reuses the audio session RX
  block instead of a 3.84 KiB stack buffer. Repeated silent/no-speech starts returned `409 busy`
  when overlapping and ended cleanly `no_speech` without panic, reset or `memory`. Two consecutive
  live speech-stimulus chains completed: run 1 `PIPE: done llm=200 tts=200 bytes=261164
  samples=130560` (capture `ms=2770 captured=88640 speech=1`), run 2 `PIPE: done llm=200 tts=200
  bytes=629804 samples=314880` (capture `ms=2690 captured=86080 speech=1`), both with sanitized
  `PIPE: heap`/`STT-REC: heap` telemetry and `get /api/llm-test/config` still reporting
  `prompt_chars=18606` and the same hash. Run 2 TTS playback reported `dma_ovf=1 result=0`
  (otherwise `dma_ovf=0 result=0`). Host `ctest` 10/10 PASS (unsanitized MinGW GCC 16.2.0,
  `-DYKV_HOST_SANITIZERS=OFF`); firmware `yankivo.bin` `0xf7630` (1,013,296 bytes, sha256
  `B7889ACB191BB90D5BA5ABA32D826C6FB9B6F1369114C49F2628C66DE76749DC`, 38% app-slot free) was
  full-layout flashed over COM7. Limits: the stimulus was a host 1 kHz WAV played through host
  `winmm`; no listening/acoustic intelligibility check is claimed (ACOUSTIC **NOT EXECUTED**), STT
  upstream was plain HTTP, and no long soak/heap-fragmentation measurement was performed.
