# Phase 1 implementation supplement — 2026-11-26 operator decisions

This document supplements [requirements v1.4](requirements-v1.4.md) where it conflicts.
Historical test requirements and evidence are not rewritten into passes.

## Scope and architecture

- One firmware chain: wake or development trigger → bounded record → direct STT → stateless direct
  LLM → direct TTS WAV → I2S playback → idle. No OpenClaw, Yankivo service, backend, agent,
  gateway identity, tool execution, database or companion application.
- No new DSP/FIR/VAD/ring/AEC integration in this simplified Phase 1. Each third 48 kHz I2S frame's
  selected 32-bit slot is right-shifted to PCM16; this is simple sample selection, not anti-alias
  filtering. Fixed duration is bounded; unrecognised or blank speech ends quietly.
- TTS accepts PCM16 mono/stereo WAV from 8-96 kHz. RIFF/fmt/data lengths are validated before
  any amplifier request; 16/24/48 kHz use integer repetition to 48 kHz, other rates (for example
  the 22.05 kHz of the configured piper voice) use bounded linear interpolation on a Q32 phase
  accumulator. (The 2026-12-18 revision lifts the earlier 16/24/48 kHz-only limit: the test
  panel's "Voice HAT'ten oynat" button rejected a piper WAV as `transfer_failed`.) No compressed
  formats, streamed LLM event, answer text logging or live microphone-to-speaker loop.
- The physical acceptance exception is the operator's exact report: **"ses kaydımı doğru ve temiz
  dinledim"**. This is an operator attestation, not a retroactive PASS for older negative evidence
  and not proof of output-volume, electrical, WER or wake-word quality.

## Configuration, transport and portal

- appcfg schema **3**. Device-local records store schema/version, generation, byte count, CRC-32
  and completeness. NVS plaintext is explicitly accepted. CRC detects accidental damage only;
  it is not encryption or authentication.
- Services have independent base URL, model, timeout and full **`Authorization: value`** input.
  Base schemes are HTTPS by default or HTTP only when `wifi.allow_insecure_http=true`. Hosts are
  DNS/IPv4 with optional port; path exactly `/v1`, no userinfo/query/fragment/control/percent tricks.
- HTTP upstream is a development choice, not TLS bypass. Official ESP-IDF HTTPS uses
  `esp_crt_bundle_attach` certificate validation; certificate-verification skipping is forbidden.
  Actual provider CA-chain verification remains a device/upstream test, not a host-test claim.
- The 192044-byte product record/WAV arena and 192-KiB TTS response are compile-time limits. HTTP
  response bodies are bounded, not unbounded streams; only the validated WAV-to-I2S conversion is
  blocked. Memory feasibility is measured on firmware build/device, never assumed from host tests.
- Empty/missing replacement service values retain old secrets; empty Wi-Fi password retains and only
  JSON `null` selects open Wi-Fi. GET exposes presence booleans only, never a secret or masked replica.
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

- Plain ESP32 uses ready ESP-SR WakeNet9s **`wn9s_hiesp`, phrase “Hi, ESP”**, not S3/P4-gated
  `wn9_hiesp`. AEC/NS/VAD/AGC are off, wake detection only and mono interleaved PCM.
- 48 kHz/10 ms RX blocks provide PCM for a tiny queue feeding AFE with its actual
  `get_feed_chunksize()`, not an assumed 512. Wake fetch runs in its own bounded task. Requests
  cannot start during upstream processing, playback or STA loss.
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
- Evidence categories stay separate: host `ctest` 9/9 PASS and the firmware build are HOST-UNIT /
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
  budget `YKV_LLM_TEST_JSON_MAX` = 12 KiB (3 NVS pages); the secret-free GET view allows
  `YKV_LLM_TEST_PUBLIC_JSON_MAX` = 12.25 KiB, and prompt request bodies are bounded by
  `YKV_LLM_TEST_REQUEST_BODY_MAX` = 16 KiB (HTTP/heap budget). Outgoing LLM/TTS request buffers
  are sized dynamically per request (`ykv_json_llm_request_size`/`ykv_json_tts_request_size`).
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
  split at sentence/word boundaries (~180 Unicode scalars) with no piece-count cap.
- Evidence: host `ctest` 9/9 PASS (HOST-UNIT, unsanitized MinGW GCC 16.2.0), firmware build
  (`yankivo.bin` `0xfb6b0` = 1,029,808 bytes at `014097b`) and COM7 flash. Device (real LLM):
  `POST /api/llm-test/config` with a system prompt -> `saved:true`, GET echoed it; a panel
  request returned HTTP 200 with the prompt marker at the start of the answer; clearing the
  prompt returned `"system_prompt":""` in GET. Pipeline end-to-end with the prompt was not
  re-recorded; ACOUSTIC **NOT EXECUTED**.
- **Service settings inside test panels and first-setup/schema-4 device evidence (2026-12-19,
  dedupe firmware `014097b`, `yankivo.bin` `0xfb6b0`).** The rejected combined `#services`
  fieldset/legend `Hizmet ayarları (STT, LLM, TTS)` and the intermediate standalone
  `.service-settings` fieldsets are gone. STT fields live permanently inside `#stt-test`, LLM
  fields inside `#llm-test`, and TTS fields inside `#tts-test`, with unique IDs and no combined
  container; moved fields keep `form="settings"` and the three test panels start `hidden disabled`
  in raw markup, toggled by `setServices()` when `wifi_ready&&connected`. Dedupe `014097b`
  removed the duplicate test-only `llm-url`/`llm-model`, `tts-url`/`tts-model`,
  `stt-url`/`stt-model` controls and `Temel URL (/v1 ile bitmeli)`, leaving exactly one
  `Temel URL` and one `Model` label per panel backed by the settings fields. SERIAL-HIL: prior
  schema-3 boot logged `No committed schema-4 configuration; opening setup AP`,
  `Incompatible appcfg schema; provisioning will replace it`, `Setup AP ready at
  http://192.168.4.1`, `config generation: 0`; after the authorized provisioning save to
  `corpse`, a fresh boot logged `Verified Wi-Fi configuration generation 1; STA-only boot`,
  `Free heap: 168384; largest: 110592; config generation: 1`,
  `STA ready: 192.168.2.117; portal http://192.168.2.117`, `Portal mDNS:
  http://yankivo.local`. NETWORK-HIL partial (host stayed on `bride`, never joined
  `yankivo-setup`): `GET /api/diagnostics` returned 200 with `firmware_version:"014097b"`,
  `generation:1`, `sta_connected:true`, `ap_active:false`, `portal_asset_bytes:12238`;
  `GET /api/config` returned `schema:4`, `wifi_ready:true`, `complete:false`, no secrets.
  Headless Chrome against the real device showed each service's fields inside its matching test
  panel and unique, exactly one `Temel URL` and one `Model` label per panel (3 total each; no old
  duplicate labels/controls), the panels visible/enabled for the staged record, no combined
  heading, `#save` before the single bottom `#stt-test`, one `#stt-test`, zero `maxlength`.
  The device `/` gzip is 12,238 bytes (sha256
  `0fba64627f4fc91bc14e3d7fce778374dc3bc5980c5d97112908ccf36904c98c`), decompressing byte-equal
  to `portal.html` (47,111 bytes, sha256
  `9d3c8c60883d56dc619ecbe8c3097b6e1f3232b1bf45e28f397adfb80fc948c6`). Limits:
  full-service save, captive prompts, BOOT30, mDNS collision and physical power-loss are NOT
  MEASURED; appcfg remains Wi-Fi-only staged (`complete:false`); ACOUSTIC **NOT EXECUTED**.
