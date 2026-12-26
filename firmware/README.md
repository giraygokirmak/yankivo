# Firmware

## Overview

This directory contains the ESP-IDF v5.4.1 product firmware for an ESP32-WROOM / NodeMCU-32S with
a Google AIY Voice HAT V1, plus retained bounded H1 diagnostics. Pin definitions and wiring limits
are in [hardware/README.md](../hardware/README.md). Product sources implement the accepted
device flow (see [product acceptance](../docs/product-acceptance.md)); `audio_dsp.c` provides the shared
IN PRODUCTION CAPTURE PATH 36-tap Q15 FIR + 3:1 single-slot converter called by
`audio_product.c`; ring/VAD helpers remain separately host-tested. Device measurements are
software evidence only in `docs/capture-dsp-measurements.md`.

The retained diagnostic commands are passive `STATUS`, a 100 ms stop-capture-then-transfer USB
capture, and bounded `TONE 3` / `TONEOFF 3`. Only one audio operation is allowed at a time; captured
PCM or a CRC-valid log is not physical acoustic proof, and a DMA counter is not audible speaker
proof. **The sole open product-risk follow-up is that Wi-Fi and provider credentials are stored in
NVS as unencrypted plaintext.** Network credentials and secrets must not be written into source
files or Git history.

## First-setup provisioning and network

- Boot stages: no valid Wi-Fi configuration opens the open `yankivo-setup` AP and portal; a
  Wi-Fi-ready configuration whose `appcfg` generation is unverified starts APSTA validation (the AP
  remains open during the STA join); a verified configuration boots STA-only.
- `appcfg` is schema 4. Older or unknown schemas never load and are never migrated; the first
  authorized provisioning save replaces an incompatible `appcfg` namespace with a fresh schema-4
  generation 1. Corrupt current-schema records fail closed rather than being overwritten.
- The portal first accepts only the strict Wi-Fi object via `POST /api/wifi` (staged schema-4 record
  with `complete=false`). After the STA join is verified and the AP closes, the portal over STA
  accepts the full settings form via `POST /api/config`. `GET /api/config` reports `wifi_ready`,
  `complete` and missing fields without secrets.
- Captive portal: AP DHCP advertises `192.168.4.1`; a bounded UDP/53 responder answers single IN/A
  queries with `192.168.4.1`; common probe paths (`/generate_204`, `/hotspot-detect.html`,
  `/connecttest.txt`, `/ncsi.txt`, and similar) and unknown browser GETs return `302` to
  `http://192.168.4.1/`. Unknown `/api/*` GETs remain JSON 404. The wildcard fallback route needs
  `configuration.uri_match_fn = httpd_uri_match_wildcard`; setup DHCP advertises DNS `192.168.4.1`
  and option 114 `http://192.168.4.1/`, and the UDP responder returns NOERROR/NODATA for non-A IN
  types so dual-stack resolvers do not stall.
- `GET /api/wifi/scan` returns at most 20 visible networks (SSID, RSSI, secure flag, strongest
  first). `GET /api/diagnostics` exposes firmware version, STA/AP state, IP, RSSI, join state, last
  join error (`auth_failed`, `ap_not_found`, `join_timeout`, `join_failed`, `disconnected`),
  generation, free heap and portal asset size. No secret or SSID password is returned or logged.
- A failed join keeps the recovery AP and portal open; a successful `GOT_IP` marks the attempt
  generation verified, closes the AP and continues in STA mode. Service-only saves reuse the
  verified Wi-Fi state; changed Wi-Fi credentials are re-validated in APSTA on the next boot.
  Runtime Wi-Fi loss retries with capped exponential backoff and never reopens the AP. Factory
  reset erases the whole `appcfg` namespace, including the `attempt` marker.
- The portal “Cihaz adi” (`wifi.device_name`) value is set on the STA and AP netifs with
  `esp_netif_set_hostname()` before `esp_wifi_start()`, so DHCP advertises it instead of the IDF
  default `espressif`; the same value is used for the mDNS hostname and instance name.

## Portal and configuration

The portal is a single-file inline HTML/CSS/JS document with no CDN, external font or external
script. `firmware/main/CMakeLists.txt` gzip-compresses `portal.html` at configure time
(`portal.html.gz`) and serves it with `Content-Encoding: gzip` to stay inside the fixed app
partition. Re-run CMake configure after HTML edits; keep the source readable and editable.

The main `#settings` form is `novalidate` and no portal input/select/checkbox carries `required`;
browser mandatory warnings are not used. The main `#save` writes the complete schema-4 `appcfg`
product configuration used by STT → LLM → TTS and `turn.c`. Panel save buttons write only the
separate test records `llmtest`, `ttstest` and `stttest`; they do not update `appcfg`. Portal
backup/restore is plaintext JSON and can contain service secrets.

Service settings live inside their own test panels: STT fields (`surl`/`smodel`/`sauth`/
`slang`/`stimeout`/`smax`) in `#stt-test`, LLM fields (`lurl`/`lmodel`/`lauth`/`ltimeout`) in
`#llm-test`, and TTS fields (`turl`/`tmodel`/`tauth`/`voice`/`ttimeout`/`speed`) in `#tts-test`.
There is no shared/combined service container or duplicated field. The fields keep
`form="settings"` association; the three test panels start `hidden disabled` and become active
when Wi-Fi is ready and connected so a staged Wi-Fi-only record (`complete:false`) can be completed
after STA verification. The single bottom `#stt-test` panel also carries the test-only
`stt-silence` control (default 600 ms, range 300–2000 ms) and the `stt-record` /
`stt-device-record` buttons.

Configuration rules:

- Each test panel has one settings-backed URL, model, timeout, Authorization line, and language or
  voice control. Base URLs accept both `http://` and `https://` (host DNS/IPv4, optional port,
  exact `/v1`, no trailing slash/query/fragment/userinfo) regardless of the legacy
  `wifi.allow_insecure_http` NVS value; that field is retained for schema compatibility but is not
  displayed or edited. HTTPS upstreams use certificate-validated ESP-IDF clients; certificate
  verification is never disabled.
- Timeout validation accepts any positive integer seconds in the 16-bit field (1–65535 s, default
  30 s) with no HTML min/max attributes or loader clamping. Panel timeouts and schema-4
  `stt.timeout_s`/`llm.timeout_s`/`tts.timeout_s` share this contract.
- Authorization is entered only through the dedicated full `Authorization: <value>` line; custom
  header rows exclude `Authorization` and reject it client-side. An empty replacement value retains
  the stored secret; GET returns header names and configured booleans, never header values. Panel
  saves clear the dedicated password input after success.
- Test records are plaintext JSON blobs in the dedicated `nvs_test` partition (`testcfg`
  namespace) under keys `llmtest`, `ttstest` and `stttest`; BOOT factory reset erases the whole
  partition. There is no fixed character-count limit on prompts, answers or TTS text: limits come
  from memory/NVS/HTTP budgets (one record fits 24 KiB JSON; `YKV_LLM_TEST_JSON_MAX` and
  `YKV_LLM_TEST_REQUEST_BODY_MAX` are 24 KiB, response buffer 16 KiB, and config/request paths are
  allocation-budgeted). `nvs_test` is 256 KiB (64 × 4 KiB NVS pages).
- The JSON/config paths use bounded in-place parsing, reject trailing garbage, embedded NUL and
  duplicate top-level fields (including `schema`), use scratch configs without the prompt, transfer
  prompt ownership out of cJSON, and write config/public/stored JSON and LLM/TTS requests with
  allocation-free writers. They parse NVS records directly into the caller config, NUL-terminate
  request bodies and release prior configs early. Test-record scratch/load objects are
  heap-allocated off the 12 KiB HTTP task stack.
- Test-panel API boundary: the backend accepts an `Authorization` name in a historical `headers`
  array for direct API callers (duplicates rejected case-insensitively; empty value retains), while
  the portal UI restricts Authorization to the dedicated field. Test-record GET returns a
  header-name array plus extras/voice/language/prompt/timeout/silence and `configured`, whereas
  `appcfg` public JSON uses per-service `authorization_header` lines and `headers_configured`
  booleans. Panel save buttons do not update `appcfg`.

## LLM, TTS and STT test panels

- **LLM panel:** `POST /api/llm-test/request` calls `{base_url}/chat/completions` with
  `stream:false`, saved model, custom headers and CA bundle validation. It returns `409 sta_down`
  when STA is down and `not_configured` before settings exist. The test-panel reader accepts both
  normal JSON completions and OpenAI-compatible SSE streams (`text/event-stream`, `data: {...}` /
  `data: [DONE]`) even if a provider streams despite `stream:false`; SSE is parsed incrementally
  without retaining the raw stream. Non-2xx upstream status is `upstream_status`; malformed 2xx
  body is `invalid_response`. The panel’s user prompt box is the user message; an optional
  `system_prompt` (`#llm-system`, validated strict UTF-8 with only TAB/LF/CR as C0 controls) is
  stored in `llmtest`, returned by GET (not a secret), and sent as the leading
  `{"role":"system","content":...}` message in the panel request, device STT→LLM→TTS pipeline and
  product `turn.c` path; an empty value sends no system message. `DELETE /api/llm-test/config`
  clears the record without mutating `appcfg`.
- **TTS panel:** `POST /api/tts-test/request` accepts `{"input":"..."}` up to the 24 KiB body/heap
  budget, sends the input without speech-provider text rewriting, split at sentence/word
  boundaries into roughly 180-scalar provider pieces with no piece-count cap (provider-specific
  text guidance belongs in the LLM system prompt), calls `{base_url}/audio/speech` with custom
  headers and CA validation, and
  streams the chunked WAV response incrementally through `httpd_resp_send_chunk` without retaining
  the full audio in RAM. Non-2xx is `upstream_status`; a 2xx body without a RIFF/WAVE prefix is
  `invalid_response`; errors before streaming are JSON and failures after streaming start abort the
  connection. The LLM panel can copy its response into the TTS input. Browser audio playback uses a
  CSP `media-src 'self' blob:` entry; the UI validates RIFF/data lengths against the received blob
  before creating the audio URL. The panel’s **Voice HAT'ten oynat** button uploads the WAV to
  `POST /api/tts-test/play`; the device validates/decodes incrementally, converts to 48 kHz 32-bit
  stereo I2S and plays through the MAX98357 amplifier via `audio_playback_start/write/finish`.
  `audio_init()` does not require the 192 KiB capture arena for playback to succeed; capture/turn
  remain gated when that allocation is unavailable. Manual `POST /api/tts-test/play` does not open
  an automatic follow-up conversation.
- **STT panel:** `POST /api/stt-test/request` accepts raw `audio/wav` (44 bytes to 1 MiB), validates
  the RIFF/WAVE prefix and streams the WAV in 2048-byte chunks as multipart `form-data` to
  `{base_url}/audio/transcriptions` (`model`, `language`, `response_format=json`,
  `temperature=0`, file `turn.wav`) without buffering the full recording in RAM; the JSON `text`
  field is normalized to one generic safe UTF-8 line (invalid bytes, controls and invisible format
  characters dropped, whitespace collapsed) and returned as `{"ok":true,"status":200,"text":"..."}`
  with printable content unchanged. Error mapping matches the other panels
  (`sta_down`, `not_configured`, `upstream_status`, `invalid_response`, `request_failed`, plus
  `invalid_wav`, `too_large`). In the browser, `MediaRecorder` plus Web Audio converts microphone
  audio to 16 kHz mono 16-bit WAV (max 30 s); `getUserMedia` requires a secure context (HTTPS or
  localhost), so the plain-HTTP LAN portal reports that limitation instead of recording.

## Capture, wake and follow-up contract

- Initial panel/wake capture and every automatic follow-up share the no-speech limit
  `STT_RECORD_NO_SPEECH_MS=6000`, inclusive of microphone warm-up. A follow-up opens only after
  successful physical `audio_playback_finish()` / `PIPE: done`, not when the TTS HTTP request or its
  final data packet arrives.
- Speech ends after the separately configured `silence_ms` (default 600 ms, range 300–2000 ms) and
  retains the original maximum capture duration. With no speech, the turn closes locally at 6000 ms
  without an STT request. `POST /api/tts-test/play` manual playback does not start automatic
  follow-up listening.
- If speech starts, capture goes through the unchanged STT → LLM → TTS chain and every successful
  playback opens the same next-turn window. A silent timeout or Stop closes locally without
  generating an LLM/TTS answer.
- While a follow-up waits for speech, the upload worker keeps a bounded 1152 ms pre-roll
  (`STT_RECORD_FOLLOWUP_PREROLL_BYTES = STT_RECORD_RING_BYTES - 4096`) plus any unconfirmed active
  blocks, trimming only older leading silence from the 40 KiB ring. After speech is accepted no PCM
  is trimmed and the provider receives the complete recording. `captured` reports retained/uploaded
  PCM; `ms` reports elapsed observation time; the silent 6000 ms window reports `dropped=0`.
- The former separate `followup_ms` parameter is removed from the model, getter, default/range
  macros, panel input and serialized output. One narrow read-only stored/backup import discards a
  single valid old `followup_ms` (0–15000); duplicate, wrong-type or out-of-range legacy values are
  rejected, and a new panel POST rejects the field. Other stored settings and the outer `appcfg`
  schema are unchanged.

## Transport, playback and build limits

- Streaming upstream responses require the lwIP tuning in `firmware/sdkconfig.defaults`:
  `CONFIG_LWIP_TCP_SND_BUF_DEFAULT` and `CONFIG_LWIP_TCP_WND_DEFAULT` are 16384,
  `CONFIG_LWIP_TCP_RECVMBOX_SIZE` is 16, `CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM` is 16,
  TTS writes are coalesced to 4096-byte chunks with `TCP_NODELAY`, `httpd.max_open_sockets` is 4,
  `CONFIG_LWIP_MAX_SOCKETS` is 10, and Wi-Fi modem power save is disabled
  (`esp_wifi_set_ps(WIFI_PS_NONE)`) on this mains-powered device. Raising the TCP window/mailbox
  beyond these values caused downstream chunk sends to fail; keep the committed values.
- Current partition layout: `factory` `0x10000`/`0x190000` (1.5625 MiB), `model`
  `0x1A0000`/`0x20000`, and `nvs_test` `0x1C0000`/`0x40000` (256 KiB, 64 NVS pages), requiring a
  full-layout flash. `POST /api/tts-test/play` passes WAV bytes through a 96 KiB stream buffer
  (`TTS_PLAY_RAW_RING_BYTES`) filled in 4 KiB chunks (`TTS_PLAY_RX_CHUNK`); a dedicated decode task
  (`ykv_ttsdec`, priority 18, stack 5120, `YKV_TTS_DECODE_BUFFER_BYTES` 1024) waits for 94208 bytes
  (~0.98 s of 48 kHz mono S16) before the first I2S write, then decodes and writes synchronously via
  `audio_playback_write` (no second PCM ring/worker). `audio_playback_finish` logs
  `TTS-PLAY: ms=<wall> dma_ovf=<underrun events> result=<err>`, sampling `dma_ovf` before
  `product_stop_audio` so idle silent-descriptor evictions during teardown are not counted.
- Known browser-upload limit: the device receive buffer can empty for roughly 0.25–1.4 s while TCP
  is held at a zero window and the sender waits for its persist probe. With the ~1 s ring this can
  appear as brief silence (`auto_clear_after_cb`, not distortion) and nonzero `dma_ovf`. Raw upload
  throughput without playback is roughly 250–450 kB/s, so the limit is the zero-window stall, not
  link capacity. Client-side downmix or mu-law was considered and deliberately deferred.
- Build constraints: use `MinSizeRel` with LTO; linker-fragment `(noflash)` objects stay non-LTO so
  cache-disabled code remains in IRAM (`cache_hal_esp32` and similar mapping entries), otherwise
  boot panics with cache disabled. The embedded CA bundle uses the common subset
  (`CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_CMN`) with `esp_crt_bundle_attach`. Build success is
  compilation/link/partition evidence only.
- Production capture uses the shared 36-tap Q15 FIR + 3:1 single-slot converter
  (`audio_dsp_convert_slot_s32`), one initialized 288-byte converter per session, on the selected
  slot only. Input is signed PCM16 in bits 31:16 (`pcm16 << 16`), clipped to +/-2147418112, with
  the documented rounded `/2^31` single-slot scale; the legacy stereo wrapper uses `/2^32`. Fixed
  duration is bounded; unrecognised or blank speech ends quietly. VAD/ring/AEC integration status
  is unchanged; measurement limits are in `docs/capture-dsp-measurements.md`.

## Thinking prompt

After capture finishes and the STT upload starts, the speaker can play the operator’s
`heartbeat.wav` prompt as a heartbeat: the prompt once per beat with 20 ms tapers on both edges,
then a 0.60 s silent gap before the next beat (cycle 6,909 + 4,800 = 11,709 source frames, about
1.46 s; gap and taper are `YKV_THINKING_GAP_FRAMES` / `YKV_THINKING_EDGE_FRAMES` in
`thinking_loop.h`). It plays at 40% of the TTS playback level
(`YKV_THINKING_VOLUME_Q16 = 40<<16/100`). The single flash asset is 8 kHz mono S16 PCM (6,909
frames, 13,818 bytes, 0.86 s) embedded in `thinking_loop_data.c`; the task renders 10 ms blocks
(80 source frames, 6 repeats, 3,840 bytes) into the 48 kHz stereo I2S path with a 0.5 s fade-in
and 0.25 s fade-out when `ykv_thinking_stop()` is called.

The prompt starts in the capture worker after its I2S release, before the STT request leaves, so it
plays in parallel with STT/LLM; `pipeline_tts_start` stops it and waits for audio-session release
before TTS playback, and `pipeline_fail`, STT errors and aborts also stop it. The thinking task is
the sole owner of the playback session (`audio_playback_start`, `_write`, `_finish` all run there;
splitting start/finish across tasks violates FreeRTOS mutex ownership). Status JSON includes
`thinking` and `think_level` (0..100, 0 during the silent gap) in `transcribing` and `pipeline`.

## Retained diagnostics and evidence limits

The retained H1 bridge tools (`tools/h1_bridge.py`, bounded `YKH+0x01` USB records) and host tests
under `tools/host-test/` are development diagnostics, not the product network protocol or proof of
physical microphone/speaker operation. Host or build checks must not be relabelled as physical,
serial, acoustic or end-to-end acceptance. See [H1 diagnostic framing](../docs/h1-serial-diagnostics.md)
and the [H1 evidence summary](../docs/h1-evidence-summary.md) for the historical diagnostic record
and its limits. LED state patterns and direct LED observations are not claimed; no GPIO is guessed
as physical or acoustic proof.
