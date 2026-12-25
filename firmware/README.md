# Firmware

## Current product status

**Physically accepted end-to-end product (2026-12-25), source baseline `da5d51d`.** The end user
confirms successful real-device STT → turn → real LLM → TTS acceptance, OpenClaw
`/v1/chat/completions` channel operation, physical ESP-SR WakeNet9s “Hi, Jason” detection,
listening/capture and upstream forwarding. Product runtime, credential/config persistence and
plaintext configuration/test-record backup/restore are also tested, active and accepted. **There is
no remaining implementation or acceptance task in these scopes.** See
[final physical acceptance](../docs/product-acceptance.md).

This directory contains the working product firmware for ESP32-WROOM / NodeMCU-32S plus retained
bounded H1 diagnostics. It uses ESP-IDF v5.4.1 and the pin definitions in
[hardware/README.md](../hardware/README.md). The product sources
(`app_config.c`, `config_store*.c`, `portal_server.c`, `wifi_mgmt.c`, `captive_portal.c`,
`provisioning.c`, `turn.c`, `wake.c`, `llm_client.c`, `audio_product.c`, `json_protocol.c`,
`wav.c` and related modules) are not merely unexecuted scaffolding: they implement the accepted
device flow. `audio_dsp.c` FIR/VAD/ring helpers have separate host-only coverage and are not the
production conversion path.

The retained diagnostic commands are passive `STATUS`, 100 ms stop-capture-then-transfer USB
capture, and bounded `TONE 3` / `TONEOFF 3`. One audio operation at a time is allowed; captured
PCM alone is not physical acoustic proof. **The sole open product-risk follow-up is unencrypted
plaintext credentials in NVS.** The rest of this file is the dated implementation/evidence log;
its `NOT EXECUTED`, `not verified`, `blocked`, staged and “no OpenClaw” clauses describe their
historical increment, not the final device status.

## First-setup provisioning (implementation, 2026-12-16)

- Boot stages: no valid Wi-Fi config opens the open `yankivo-setup` AP and portal; a Wi-Fi-ready
  config whose `appcfg` generation is unverified starts APSTA validation (AP remains open while
  the STA join is attempted); a verified config boots STA-only. A pre-schema-4 `appcfg` never
  loads and is never migrated; the first authorized provisioning save replaces the incompatible
  namespace with a fresh schema-4 generation 1 (corrupt current-schema records still fail closed).
- The portal first accepts only the strict Wi-Fi object via `POST /api/wifi` (a staged schema-4
  record with `complete=false`). After the Wi-Fi join is verified and the AP closes, the portal
  over STA accepts the full settings form via `POST /api/config`. `GET /api/config` reports
  `wifi_ready`, `complete` and missing fields without secrets.
- Captive portal: AP DHCP advertises `192.168.4.1`; a bounded UDP/53 responder answers single
  IN/A queries with `192.168.4.1`; common probe paths (`/generate_204`, `/hotspot-detect.html`,
  `/connecttest.txt`, `/ncsi.txt`, etc.) and unknown browser GETs return `302` to
  `http://192.168.4.1/`. Unknown `/api/*` GETs remain JSON 404.
- `GET /api/wifi/scan` returns at most 20 visible networks (SSID, RSSI, secure flag, strongest
  first). `GET /api/diagnostics` exposes firmware version, STA/AP state, IP, RSSI, join state,
  last join error (`auth_failed`, `ap_not_found`, `join_timeout`, `join_failed`,
  `disconnected`), generation, free heap and portal asset size. No secret or SSID password is
  returned or logged.
- A failed join keeps the recovery AP and portal open; a successful `GOT_IP` marks the attempt
  generation verified, closes the AP and continues in STA mode. Service-only saves reuse the
  verified Wi-Fi state; changed Wi-Fi credentials are re-validated in APSTA on next boot. Runtime
  Wi-Fi loss retries with capped exponential backoff and never reopens AP. Factory reset erases
  the whole `appcfg` namespace, including the `attempt` marker.
- LLM test panel: the portal embeds a separate `LLM test paneli` fieldset for an
  OpenAI-compatible `/v1` endpoint (base URL, model, timeout, dedicated full `Authorization: <value>`
  line, and up to 8 custom headers excluding `Authorization`) and a prompt box with its own
  response `<div>` (`#llm-response`). Settings are stored as a plaintext JSON blob in the
  dedicated `nvs_test` partition (`testcfg` namespace, `llmtest` key; old `appcfg` test records are
  not migrated and BOOT factory reset erases the whole partition). `GET /api/llm-test/config`
  never returns header values, only header names and `configured`; an empty header value on POST
  retains the stored secret for that header. Managed headers (`Content-Type`, `Accept`, `Host`,
  etc.) and CR/LF values are rejected; the portal rejects `Authorization` in custom-header rows
  because it is entered only through the dedicated `lauth` field. The device-side proxy
  `POST /api/llm-test/request` calls `{base_url}/chat/completions` with `stream:false` using the
  saved custom headers and CA bundle validation; it returns `409 sta_down` when the STA link is
  down and `not_configured` before settings exist. `DELETE /api/llm-test/config` clears the
  record without mutating `appcfg`. The test-panel reader accepts both a normal JSON completion
  body and an OpenAI-compatible SSE stream (`text/event-stream`, `data: {...}` / `data: [DONE]`)
  even when a provider streams despite `stream:false`; SSE is parsed incrementally so the raw
  stream is not retained and long streams do not hit the non-stream JSON body bound. A non-2xx
  upstream status is reported as `upstream_status`; a malformed 2xx body is `invalid_response`.
  Live LAN check through the device: a deliberate fake token surfaced HTTP 401, and a configured
  authorized endpoint returned a real model completion (`{"ok":true,"status":200,
  "response":"..."}`). This is command-level LLM test-panel evidence; full STT/turn/TTS
  provider acceptance was not yet claimed. The later full product/physical acceptance is complete.
  Panel saves update only `llmtest`/`ttstest`/`stttest`;
  the main `#save` updates the schema-4 `appcfg` product configuration.
- TTS test panel: a sibling `TTS test paneli` fieldset provides an OpenAI-compatible `/v1`
  endpoint (base URL, model, voice id, timeout, dedicated full `Authorization: <value>` line, and
  up to 8 custom headers excluding `Authorization`) stored as plaintext JSON in the dedicated
  `nvs_test`/`testcfg` store under key `ttstest` (the whole partition is erased by factory reset;
  GET returns header names only, never values).
  `POST /api/tts-test/request` accepts the same `{"input":"..."}` envelope with no fixed character
  cap (bounded only by the 24 KiB request body/heap budget; longer text is spoken in ~180-scalar
  sentence/word pieces with no piece-count cap), calls
  `{base_url}/audio/speech` with custom headers and CA validation, and streams the chunked WAV
  response incrementally through `httpd_resp_send_chunk` without retaining the full audio in
  RAM. A non-2xx upstream status is `upstream_status`; a 2xx body that does not begin with a
  RIFF/WAVE header is `invalid_response`; errors before streaming are JSON, failures after the
  stream starts abort the connection. The LLM panel copies its response into the TTS input, and
  the TTS panel's "LLM yanitini TTS'e gonder" button sends the LLM response directly; the
  returned audio is exposed in an `<audio controls>` element for playback. Local chunked WAV
  mock through the device returned byte-identical audio/wav and confirmed the saved header was
  sent. Panel/POST and stored-record timeout validation accept any positive integer seconds
  value in the stored 16-bit field (1-65535 s, default 30 s), matching schema-4 `appcfg`, and the
  portal inputs have no HTML min/max attributes or loader clamping. Large streaming checks after the lwIP tuning fix: fast 2 MiB mock (3/3 runs) and
  5 ms/chunk paced 1 MiB mock (2/2 runs) completed byte-identical without stalling, and a live
  command-level TTS test-panel request to the configured real provider returned HTTP 200,
  169004-byte RIFF/WAVE in 10.9 s (saved Authorization header name present, value never read
  back), and a longer real request completed with a 2672684-byte RIFF/WAVE response. Playback in the browser: the CSP now
  includes `media-src 'self' blob:` (without it `default-src 'none'` blocked the blob audio URL,
  so the native player stayed at 0:00 / 0:00 with play disabled); the UI also validates the
  RIFF/data lengths against the received blob before creating the audio URL and reports decode
  errors. Headless Chrome checks against both a local mock WAV and the real provider reached
  `readyState=4`, positive duration and `play()` success. A **Voice HAT'ten oynat** button in the
  same fieldset uploads the received WAV blob to `POST /api/tts-test/play`; the device validates
  and decodes the WAV incrementally (no full-audio RAM buffer), converts it to the 48 kHz 32-bit
  stereo I2S stream and plays it through the MAX98357 amplifier path via
  `audio_playback_start/write/finish`. The 192 KiB capture arena is no longer required for
  `audio_init()` to succeed, so hardware playback works even when that contiguous allocation is
  unavailable (capture/turn remain gated). Live checks: a 48044-byte 0.5 s mock WAV uploaded to
  the flashed device returned `{"ok":true,"bytes":48044,"samples":24000}` in 0.65 s; truncated
  WAV returned `400 invalid_wav`, wrong Content-Type `415 wav_required`; headless Chrome sent a
  real 92204-byte TTS response and the button reported completion. This is command-level
  test-panel evidence only (no acoustic measurement); full product STT/turn/TTS upstream
  acceptance remains **NOT EXECUTED**.
- STT test panel (2026-12-17): a sibling `STT test paneli` fieldset provides an OpenAI-compatible
  `/v1` endpoint (base URL, model, language, numeric timeout 1-65535 s default 30 s, dedicated full
  `Authorization: <value>` line, and up to 8 custom headers excluding `Authorization`) stored as
  plaintext JSON in the dedicated `nvs_test`/`testcfg` store under key `stttest` (the whole
  partition is erased by factory reset; GET returns header names only, never values; an empty
  header value on POST retains the stored secret). The
  shared test-panel record also carries `language` (default `tr`), `silence_ms` (600 ms default,
  300–2000 ms). There is no separate follow-up timeout parameter, panel field or disabled mode.
  Immediately after successful physical Voice HAT TTS teardown, the microphone opens for a
  follow-up without another wake phrase or chime. Initial and recurring no-speech turns share
  `STT_RECORD_NO_SPEECH_MS=6000`, inclusive of warm-up. If the user speaks, the recording goes
  through STT/LLM/TTS and every successful playback opens the same next-turn window again;
  no speech for those 6 s closes the session locally without an STT request. While a follow-up
  waits for speech, the upload worker keeps a bounded 1152 ms pre-roll of leading PCM plus any
  unconfirmed active speech blocks, discarding older leading silence from the 40 KiB ring; after
  speech is accepted nothing is trimmed and the provider receives the complete recording. The
  removed old timeout, if present in one previous NVS/backup import, is discarded without changing
  any other stored setting or the outer appcfg schema. New panel POST rejects that field.
  Speech then ends after the separate `silence_ms` window and retains the original maximum capture
  duration. The tested physical acceptance is recorded below; host tests alone cannot prove this
  multi-turn device behavior.
  The browser records from the microphone with `MediaRecorder`, decodes the clip with
  Web Audio and converts it to 16 kHz mono 16-bit WAV (max 30 s) in the page, then POSTs the raw
  `audio/wav` body (44 bytes to 1 MiB) to `POST /api/stt-test/request`. The device validates the
  RIFF/WAVE prefix and streams the WAV in 2048-byte chunks into a `multipart/form-data` request
  to `{base_url}/audio/transcriptions` (`model`, `language`, `response_format=json`,
  `temperature=0`, file `turn.wav`) without buffering the full recording in RAM; the JSON `text`
  field is returned as `{"ok":true,"status":200,"text":"..."}` and shown in the panel's
  `#stt-response` div. Error mapping matches the other panels (`sta_down`, `not_configured`,
  `upstream_status`, `invalid_response`, `request_failed`, plus `invalid_wav`, `too_large`).
  Browser microphone capture (`getUserMedia`) is only available in a secure context (HTTPS or
  localhost); on the plain-HTTP LAN portal the page reports that limitation instead of
  recording. At that historical increment host tests were 7/7 PASS and the firmware built cleanly
  (`yankivo.bin` = `0x101120`, 43% app slot free); later device evidence is recorded below. Full
  product STT/turn/TTS REAL-UPSTREAM acceptance remains **NOT EXECUTED**.
- Streaming stall fix (2026-12-16): concurrent outbound upstream reads (`esp_http_client_read`)
  and downstream chunked writes (`httpd_resp_send_chunk`) on the same portal task stalled with
  the default 5760-byte lwIP TCP send window/buffer, eventually dropping the connection and
  leaving the single portal task blocked in send for ~30 s. `firmware/sdkconfig.defaults` now
  raises `CONFIG_LWIP_TCP_SND_BUF_DEFAULT` and `CONFIG_LWIP_TCP_WND_DEFAULT` to 16384,
  `CONFIG_LWIP_TCP_RECVMBOX_SIZE` to 16 and `CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM` to 16; the
  TTS client coalesces writes to 4096-byte chunks and the streaming response socket sets
  `TCP_NODELAY`; `httpd` limits `max_open_sockets` to 4 to reserve lwIP sockets for outbound
  test-panel clients (`CONFIG_LWIP_MAX_SOCKETS=10`). Wi-Fi modem power save is disabled
  (`esp_wifi_set_ps(WIFI_PS_NONE)`) on this mains-powered device to avoid sleep latency spikes
  during long audio streams.
- Voice HAT playback buffering and telemetry (2026-12-17): the historical partition layout gave
  the app `0x10000`/`0x1C0000` (1.75 MiB) and `model` `0x1D0000`/`0x20000` (128 KiB) with 64 KiB
  free at the tail; the current layout for long-prompt test storage is `factory`
  `0x10000`/`0x190000` (1.5625 MiB), `model` `0x1A0000`/`0x20000` and `nvs_test`
  `0x1C0000`/`0x40000` (256 KiB, 64 NVS pages), requiring a full-layout flash. At that historical
  increment `yankivo.bin` was `0x1001e0` bytes (43% of the app slot free). `POST /api/tts-test/play`
  hands received WAV bytes to a 96 KiB stream buffer (`TTS_PLAY_RAW_RING_BYTES`) filled by the HTTP
  worker in 4 KiB chunks (`TTS_PLAY_RX_CHUNK`); a dedicated decode task (`ykv_ttsdec`, priority 18,
  stack 5120, `YKV_TTS_DECODE_BUFFER_BYTES` 1024) waits until 94208 bytes (~0.98 s of 48 kHz mono
  S16) are buffered before the first I2S write, then decodes and writes each block synchronously
  through `audio_playback_write` (no second PCM ring/worker). `audio_playback_finish` logs one line
  `TTS-PLAY: ms=<wall> dma_ovf=<underrun events> result=<err>`, with `dma_ovf` sampled before
  `product_stop_audio` so idle silent-descriptor evictions during teardown are not counted. Host
  tests 7/7 PASS (GCC 16.2.0 unsanitized). On device (COM7, RSSI -72..-77 dBm): three consecutive
  `curl` uploads of the real 1,274,924-byte / 13.28 s WAV returned
  `{"ok":true,"bytes":1274924,"samples":637440}` with `TTS-PLAY: ms=13263 dma_ovf=0 result=0`
  (cold boot included), and five `/api/tts-test/request` runs returned the full 1,274,924 bytes.
  lwIP stays at the committed values (send buffer 16384, window 16384, recv mailbox 16, no
  `TCP_WND_UPDATE_THRESHOLD` override): raising the window to 32768 and the mailbox to 25 and
  forcing the window-update threshold made downstream `/api/tts-test/request` chunk sends fail
  with `httpd_sock_err: error in send : 11` after exactly 20072 bytes and was reverted. Known
  limit: with the real browser upload the device's receive buffer sometimes empties for
  0.25-1.4 s when the sender is held on a zero TCP window and waits for its persist probe
  (diagnostic `rx` counter stopped advancing while the ring drained); with a ~1 s ring this shows
  up as brief silence (`auto_clear_after_cb`, not distortion) and `dma_ovf` up to 241 in some
  headless-Chrome runs, while other runs report `dma_ovf=0`. Raw upload throughput without
  playback is 250-450 kB/s, so the limit is the zero-window stall, not link capacity. Halving the
  upload rate (client-side 24 kHz downmix, which the decoder already upsamples by 2x, or mu-law)
  was evaluated and deliberately deferred; no acoustic measurement exists and full product
  STT/turn/TTS REAL-UPSTREAM acceptance remains **NOT EXECUTED**.
- Embedded portal asset: `portal.html` is single-file inline HTML/CSS/JS with no CDN, external
  font or external script; current source size is **49,988 bytes** (sha256
  `969a210a8720213556556880f67f485748f5b6c65e4349a8820caf9ec693cf81`, strict UTF-8, zero `maxlength`,
  zero `required`, `#settings novalidate`). To stay inside the fixed 1 MiB app partition,
  `firmware/main/CMakeLists.txt` gzip-compresses it at configure time (`portal.html.gz`; current
  build/device asset 12,962 bytes, sha256
  `29d37adf524057c0639ee7dc61523eec1bad313133b833acc0479bb5f1be32da`) and serves it with
  `Content-Encoding: gzip`. The source remains readable/editable; re-run CMake configure (idf.py
  does automatically via the configure dependency) after HTML edits.
- Historical build check (2026-12-16): host tests 7/7 PASS (GCC 16.2.0, unsanitized); ESP-IDF v5.4.1
  `idf.py build` with `MinSizeRel` and LTO produced `yankivo.bin` = 0xFF7F0 bytes, leaving
  0x0810 bytes free in the fixed 1 MiB factory partition. Linker-fragment `(noflash)` objects
  are kept non-LTO so cache-disabled code stays in IRAM (`cache_hal_esp32` and other mapping
  entries); without that, LTO moves them to flash and boot panics with cache disabled. The
  embedded CA bundle uses the common subset (`CONFIG_MBEDTLS_CERTIFICATE_BUNDLE_DEFAULT_CMN`)
  and `esp_crt_bundle_attach` remains the validation path. Build success is compilation/link/
  partition evidence only.
- Device hostname: the portal "Cihaz adi" (`wifi.device_name`) value is set on the STA and AP
  netifs with `esp_netif_set_hostname()` before `esp_wifi_start()`, so DHCP advertises it instead
  of the IDF default `espressif`; the same value is used for the mDNS hostname and instance name.
- Captive portal details: the wildcard fallback route requires
  `configuration.uri_match_fn = httpd_uri_match_wildcard` (the default matcher is exact-string
  only, so probe paths returned 404 JSON and no redirect). Setup DHCP advertises DNS
  `192.168.4.1` and option 114 `http://192.168.4.1/`; the UDP/53 responder returns A
  `192.168.4.1` and NOERROR/NODATA for other IN types so dual-stack resolvers do not stall.
- Device boot smoke (2026-12-16, COM7): after flash/reset, boot reaches `app_main`, logs
  `No committed schema-4 configuration; opening setup AP` and `Setup AP ready at
  http://192.168.4.1`; a Windows WLAN scan lists open SSID `yankivo-setup`. `audio_init()`
  currently returns `ESP_ERR_NO_MEM` (257) because its 192044-byte contiguous arena exceeds the
  largest internal free block (131072 bytes), so the portal starts without turn/wake; the portal
  is no longer gated on audio initialization. Audio memory feasibility remains a separate open
  issue.
- Device probe check (2026-12-16, Windows PC joined the AP): DHCP assigned `192.168.4.2` with
  gateway/DNS `192.168.4.1`; DNS A returned `192.168.4.1`, AAAA returned NODATA; HTTP GETs for
  Windows `connecttest.txt`, Android `generate_204` and Apple `hotspot-detect.html` returned
  `302 Found` with `Location: http://192.168.4.1/`; `/` returned the embedded portal (200,
  gzip portal asset) and unknown `/api/*` returned JSON 404. This is command-level device probe
  evidence, not confirmation that each OS auto-opened its captive-portal UI.
- Service settings inside their test panels, dedupe review and schema-4 first-setup device
  verification (2026-12-19, current firmware `332c19f-dirty`, `yankivo.bin` `0xfb720` =
  1,029,920 bytes, sha256
  `bd60797757577efa67bf3c279b63c3e2c97c3fd86ff693cb0c0115a243be06c5`, COM7; prior dedupe/first-setup
  images `014097b`/`0xfb6b0`, `0xfb6e0` and `de04107-dirty`/`0xfba80` are historical): the rejected combined `#services`
  fieldset/legend and the intermediate standalone `.service-settings` fieldsets are gone; STT
  fields (`surl`..`smax`) live only in `#stt-test`, LLM fields (`lurl`..`ltimeout`) only in
  `#llm-test`, and TTS fields (`turl`..`speed`) only in `#tts-test`, with no duplicate field or
  shared container. Dedupe `014097b` removed the duplicate test-only `llm-url`/`llm-model`,
  `tts-url`/`tts-model`, `stt-url`/`stt-model` controls and `Temel URL (/v1 ile bitmeli)`; the
  final review removed the duplicate test-only `llm-timeout`, `tts-voice`, `tts-timeout`,
  `stt-language` and `stt-timeout` controls, leaving `ltimeout`/`ttimeout`/`stimeout` (numeric,
  default 30 s, no HTML min/max limits), `voice`, `slang`, one dedicated Authorization line (`lauth`/`tauth`/`sauth`) per
  panel, and `stt-silence` as the sole test-only service setting. Each panel has exactly one
  `Temel URL` label/control, one `Model` label/control, one timeout label/control, one
  Authorization label/control, and one language or voice label/control where applicable; loaders
  fill retained URL/model/language/voice only when empty or when a test record exists, and
  clearing a test config restores matching `appcfg` values when present, otherwise defaults.
  Custom-header rows reject `Authorization` client-side; panel saves submit the dedicated full
  `Authorization: <value>` line or retain the stored test auth with an empty value, and only
  update `llmtest`/`ttstest`/`stttest` (the main `#save` updates `appcfg`). Panel/POST and
  stored-record timeout validation accept any positive integer seconds value in the stored
  16-bit field (1-65535 s, default 30 s); the portal cannot clamp loaded values. The
  fields keep `form="settings"` association so they submit with `#save`; all three test panels
  start `hidden disabled` in raw markup and `setServices()` toggles them when
  `wifi_ready&&connected` (staged `complete:false` records can be completed after STA
  verification). After the authorized provisioning save to `corpse`, the boot log (earlier image
  `0xfb6e0`) shows `Verified Wi-Fi configuration generation 1; STA-only boot`, `Free heap:
  168384; largest: 110592; config generation: 1`, `STA ready: 192.168.2.117; portal
  http://192.168.2.117`, `Portal mDNS: http://yankivo.local` (SERIAL-HIL). Over LAN HTTP
  (`bride`; host never joined `yankivo-setup`): current `GET /api/diagnostics` returned 200 with
  `firmware_version:"332c19f-dirty"`, `generation:1`, `sta_connected:true`, `ap_active:false`,
  `ip:"192.168.2.117"`, `join_state:"connected"`, `last_error:""`,
  `free_heap:162548-162856`, `portal_asset_bytes:12962`, RSSI -66 dBm; `GET /api/config`
  returned 200 with `schema:4`, `wifi.ssid:"corpse"`, `password_configured:true`,
  `wifi_ready:true`, `complete:false` and no secret values; the three test-config GETs returned
  200 schema 1 with empty endpoints/model, `language:"tr"`, `system_prompt:""`, `timeout_s:30`,
  `silence_ms:600`, `headers:[]`, `extras:[]`, `configured:false`. Live COM7 POST/GET/update/DELETE checks for LLM/TTS/STT test records all returned 200 (HTTP
  `http://192.168.2.10:2099/v1` saved; trailing slash returned 400 `invalid_base_url`; update
  applied `auto2`/45 s; DELETE cleared to `configured:false`) with no reset or panic after the
  test-record scratch/load objects were heap-allocated off the 12 KiB HTTP task stack. The
  embedded portal gzip asset is 12,962 bytes (sha256
  `29d37adf524057c0639ee7dc61523eec1bad313133b833acc0479bb5f1be32da`) and decompresses
  byte-equal to `portal.html` (strict UTF-8 49,988 bytes, sha256
  `969a210a8720213556556880f67f485748f5b6c65e4349a8820caf9ec693cf81`, zero `maxlength`, zero
  `required`, `#settings novalidate`, no `id="insecure"`/`allow_insecure_http` markup, no
  `id="services"`/`.service-settings` and no combined `Hizmet ayarları (STT, LLM, TTS)` heading,
  single bottom `#stt-test`). A mocked-fetch headless-Chrome DOM check passed 52/52 assertions; a
  live-device headless-Chrome DOM check passed 31/31 checks on the prior asset and confirmed `#save` precedes the
  single bottom `#stt-test`, the three test panels are visible/enabled for the staged
  `wifi_ready&&connected` record with each service's fields inside its matching panel and unique,
  exactly one timeout/Authorization/URL/model label and control per panel, one STT language, one
  TTS voice, the default 0.6 s silence status text, no old duplicate controls and the status
  `Wi‑Fi bağlı. Şimdi STT, LLM ve TTS ayarlarını tamamlayın.` Host `ctest` 10/10 PASS is an
  **unsanitized** MinGW GCC 16.2.0 build (`-DYKV_HOST_SANITIZERS=OFF`; MinGW configure reported
  `YKV_SANITIZER_RUNTIME_WORKS - Failed`), so no ASan/UBSan result is claimed. Long-prompt storage
  update: the 24 KiB `llmtest` JSON record and 18,606-character system prompt are covered by the
  dedicated `nvs_test`/`testcfg` `llm_test_store_mock` suite and the exact-budget tests; the
  256 KiB partition (64 pages) accommodates three max-sized records plus one replacement version;
  compile-time `YKV_LLM_TEST_NVS_PAGE_SIZE` is 4096 and `YKV_LLM_TEST_JSON_MAX`/
  `YKV_LLM_TEST_REQUEST_BODY_MAX` are 24 KiB (`YKV_LLM_TEST_PUBLIC_JSON_MAX` = 24 KiB + 256 bytes).
  Retained `appcfg` test records are explicitly not migrated.
- Long-prompt heap-budget refactor (2026-12-20): the 18,606-character save's `400 {"error":"memory"}`
  came from simultaneous heap allocations on the board's ~110,592-byte largest free block (two
  config structs, POST body, prior prompt, parsed cJSON tree/prompt copy and cJSON print growth)
  once the prompt reached ~17.1–17.5 KiB. The save/load/request paths now parse length-bounded JSON
  in place, reject trailing garbage/embedded NUL/duplicate top-level fields (including `schema`),
  use scratch configs without the prompt, transfer prompt ownership out of cJSON, serialize
  config/public/stored JSON and LLM/TTS request bodies with allocation-free writers, parse NVS
  records directly into the caller's config, NUL-terminate request bodies and release the prior
  config early. No prompt character cap was added. Host tests use GNU ld `--wrap` allocation
  accounting with a 110,592-byte ceiling for the 18,606-character apply/public/stored/request/TTS
  and NVS save/load cases; fresh host `ctest` is 10/10 PASS (unsanitized MinGW GCC 16.2.0,
  `-DYKV_HOST_SANITIZERS=OFF`). Final firmware `yankivo.bin` is `0xf67f0` (1,009,648 bytes, sha256
  `90044bf85a4f257f231f9917d8d62f804ecbc32da9dc3ed1098a77b519eda6b0`, 38% app-slot free), flashed
  full-layout over COM7. Live `82e1703-dirty`: 18,606-character UTF-8 prompt with quotes/backslash/
  newline/tab saved `200 {"saved":true}`, GET matched exact UTF-8 bytes, panel LLM request returned
  `200 {"ok":true,"status":200,"response":"Pong."}`, embedded-NUL input returned `400
  {"error":"invalid_input","field":"input"}`, `P*18606` restored and requested 200 with no
  reset/panic (`generation:1`, `sta_connected:true`, `free_heap:154332-163100`, portal asset
  12,962 bytes). The prior `401`/`502` was an invalid stored upstream token, not a request-path bug.
- Review boundaries/remaining findings: the test-record backend API still accepts `Authorization`
  as a header name in its historical `headers` array for direct API callers (duplicates rejected
  case-insensitively and empty value retains; the portal UI restricts Authorization to the
  dedicated field), test-record GET returns a header-name array plus extras/voice/language/prompt/
  timeout/silence and `configured` rather than `appcfg`'s `headers_configured`-only view, and
  panel save buttons do not update `appcfg` (documented in the portal footer). The canonical
  requirements describe a strict `headers_json` public grammar on `appcfg` while the implemented
  public `appcfg` contract uses per-service `authorization_header` line strings and `headers_configured`
  booleans; this implementation/canonical difference is recorded, not silently resolved.
- **Historical limitations at that image/date:** Android/iOS/Windows captive prompts, full-service
  save to `complete:true` and reboot persistence, join/recovery timing, BOOT30, mDNS collision
  suffix and power-loss wrap had not yet been verified. `appcfg` was staged Wi-Fi-only and the
  chain had not yet been re-recorded on that image. These are no longer pending feature work: the
  end user subsequently completed physical product, runtime, store and backup/restore acceptance.
  Precise unpreserved formal metrics remain documentary fields only, not an implementation backlog.
  Host-unit tests
  for provisioning helpers and portal asset hygiene are not NETWORK-HIL or full device acceptance
  evidence.

Current results and full artifact hashes are in the
[H1 evidence summary](../docs/h1-evidence-summary.md). New authorized image
`D1B03A99566579A97641D41FC9B20F219CEBEAE21456BEA55022644306CBCBCD` passes the unchanged
explicit-write software counter gate in both its enabled/disabled 3 s operations. It has 29
qualifying contiguous 100 ms host windows in enabled and zero disabled; it does not close H1.
The former image `AEB08F61...4A7` retains its historic failure, and its 16 RAW transport records
are not reassigned. H0 has partial operator identity observations. On 2026-11-26 wrong-pinout-based
previous wiring was disclosed and the seven corrected routes were operator-traced. Operator later
reported no external 5 V, unpowered continuity cross-check and VIN-to-pin-2 only; numeric
measurements and adapter label remain absent. LED identity/polarity remain **NOT VERIFIED**.
No GPIO is guessed or treated as physical/acoustic proof.
The required boot/AP/STA/idle/capture/process/play/error LED patterns are not documented as
implemented and no direct LED observation is claimed.

- HTTPS chain and record-path stabilization (2026-12-20): with the saved 18,606-character
  `system_prompt` (`sha256` prefix `52bdc7d2d4c8b7b3`), two consecutive live device chains using
  real HTTPS LLM (`model:"auto"`) and TTS (`openbmb/VoxCPM2`) tunnel endpoints plus local HTTP STT
  reached `capturing -> transcribing -> pipeline(llm 200) -> pipeline(tts 200) -> done`:
  `PIPE: done llm=200 tts=200 bytes=261164 samples=130560` and `bytes=629804 samples=314880`
  (captures `ms=2770 captured=88640` and `ms=2690 captured=86080`, both `speech=1`). Run 1 TTS
  `dma_ovf=0 result=0`, run 2 `dma_ovf=1 result=0`. Sanitized `PIPE: heap`/`STT-REC: heap` lines
  recorded free/largest/min heap and stack watermarks; diagnostics showed `sta_connected:true`,
  `generation:1`, `free_heap` ~150.5-150.7 KiB and no `memory`, reset or panic. The record/upload
  path now refuses a new start while `s_record_worker_busy`, blocks start while status readers
  stream heap transcript/answer pointers, uses the shared 8 KiB STT response cap, wipes shrunk
  transcripts by live capacity and reuses the audio session RX block instead of a 3.84 KiB capture
  stack block; three follow-up silent captures returned `409 busy` on overlap and ended cleanly
  `no_speech`. Host `ctest` 10/10 PASS (unsanitized MinGW GCC 16.2.0,
  `-DYKV_HOST_SANITIZERS=OFF`); `yankivo.bin` `0xf7630` (1,013,296 bytes, sha256
  `B7889ACB191BB90D5BA5ABA32D826C6FB9B6F1369114C49F2628C66DE76749DC`, 38% app-slot free) was
  full-layout flashed over COM7. Limits: host 1 kHz WAV stimulus, no acoustic/listening result
  (ACOUSTIC **NOT EXECUTED**), STT plain HTTP, no soak.

- Superseded separate-timeout increment (2026-12-25): after successful Voice HAT TTS
  teardown, playback/task handoff took 5 ms and the first captured PCM arrived after 36 ms.
  The API-stimulated first question was followed by two automatic firmware handoffs, producing
  three physical-speaker questions and three completed STT -> LLM -> TTS answers. All captures
  had `speech=1`, HTTP 200 STT and `dropped=0`; captured/uploaded PCM matched exactly at
  56000, 74560 and 94080 bytes. A fourth window configured to 600 ms closed at exactly
  `ms=600 speech=0` without creating a fourth STT request, followed by
  `FOLLOWUP: closed without speech` and restored wake listening. Separate physical regressions
  accepted a new `POST /api/stt-test/record/start` (202) after silent timeout, and after a live
  follow-up stream was stopped (202; no subsequent LLM/TTS answer). The stopped capture ended
  at 310 ms and may discard the late tail still inside the capture ring; that intentional abort
  is distinct from the three lossless normal-turn uploads. The configuration host suite is
  **11/11 PASS** (host-only, unsanitized); embedded portal JavaScript passed syntax checking.
  `yankivo.bin` is 976208 bytes (`0xee550`, 40% app slot free), SHA-256
  `C6CD6CE90CEFAB0DB55236BE52E576D8039E246C95A5F8608D6CFEFCCB7E8ED0`.
  It was app-only flashed at `0x10000` with `Hash of data verified`; **NVS was not erased**.
  Live end-silence was 1000 ms; the former optional follow-up window was 600 ms. Acceptance used
  configured real providers while the laptop speakers/microphone supplied/witnessed physical
  audio; upstream transcripts are intentionally not copied here. This proves the recurring
  configured sequence and close/restart paths, not an arbitrary-length soak or a new end-user
  product acceptance. That result is withdrawn as broad human-use acceptance: playback teardown
  correctly consumed 5 ms and first audio arrived at 36 ms, but the 600 ms observation window
  expired before a human-scale reply. A controlled 1000 ms post-playback delay was measured at
  `ms=600 speech=0 peak=22 level_max=14 noise=3 ended=2`, no second answer, local close. That
  separate-timeout image is superseded by the shared-6000 ms acceptance below. Earlier operator
  product acceptance and plaintext-NVS risk boundary remain unchanged.

- Shared 6000 ms follow-up acceptance (2026-12-25): after app-only flash of the rewritten
  shared-timeout image, API config still reported `configured=true`, `silence_ms=1000`, no
  `followup_ms` output property, and `idle` with NVS preserved (the old stored field was tolerated
  only during stored import). With configured real providers and laptop speaker/microphone
  physical audio, a first API-stimulated utterance and three automatic follow-ups were each
  delivered **1000 ms after the successful `PIPE: done` playback-completion log**; all four
  captures had `speech=1`, HTTP 200 STT, `dropped=0`, and exact captured/uploaded PCM equality:
  91200, 110144, 134720 and 109760 bytes. Handoffs consumed 5 ms and first captured PCM arrived
  at 36 ms. A fifth silent follow-up closed locally at exactly `ms=6000 speech=0 dropped=0
  ended=2` with no fifth STT upload (`captures=5 uploads=4`), then `FOLLOWUP: closed without
  speech` restored WakeNet. The bounded pre-roll retained 37184 bytes of leading silent PCM while
  preserving the full 6000 ms observation window (`captured` reports retained PCM, `ms` reports
  elapsed capture). Separate controls: silent 6000 ms close accepted a fresh
  `POST /api/stt-test/record/start` (202) after returning to `idle`; Stop during a live delayed
  follow-up upload (202) closed locally with `FOLLOWUP: closed without speech`, produced no second
  LLM/TTS answer (`playback_count=1`), restored WakeNet, and accepted a fresh start (202).
  Earlier physical iterations of this new image were rejected, not counted as acceptance: the
  first exposed a full-ring `dropped=472` silent-window overflow, and the next exposed leading-PCM
  trimming before speech confirmation. The bounded pre-roll plus pending-active-block guard and
  retained-PCM `captured` accounting fixed both; the final passing run is the one recorded above.
  Host suite is **12/12 PASS** (host-only, unsanitized; includes narrow legacy
  `followup_ms` import/rollback and bounded pre-roll trim checks); embedded portal JavaScript
  passed syntax checking. `yankivo.bin` is 976192 bytes (`0xee540`, 40% app slot free), SHA-256
  `E6FFC214C18B86CDCD043E81F8D0DD2047564E2C09F96E76554D35CC283C265E`, app-only flashed at
  `0x10000` with `Hash of data verified`; **NVS was not erased**. This is a controlled physical
  regression, not a claim of arbitrary-length soak or broad end-user product acceptance. Earlier
  operator product acceptance and plaintext-NVS risk boundary remain unchanged.

- **12-turn physical follow-up regression (2026-12-25, same `E6FFC214...283C265E` image):**
  one API-stimulated first turn plus 11 automatic follow-ups completed **12/12 answers**, each
  delivered 1000 ms after the successful `PIPE: done` log while alternating continuous-speech
  WAV stimuli (1650 ms and 2340 ms; no internal pause). All 12 captures had `speech=1`, `ended=1`,
  `dropped=0`, HTTP 200 STT, and exact `captured == uploaded pcm` (108480–142464 bytes; total
  1468224 bytes). **No turn ended early:** capture close occurred 610–1140 ms after the speaker
  write finished in every turn (short-WAV captures 3390–3740 ms, mean 3515 ms; long-WAV captures
  3950–4510 ms, mean 4165 ms). Each handoff logged 5 ms / first PCM 36 ms; next stimulus started
  1000–1032 ms after `PIPE: done`; all 24 playback-finish lines (including thinking audio) had
  `dma_ovf=0 result=0` (answer playback 1.24–9.28 s; one 98.7 s `THINK` interval affected answer
  latency only). The final silent
  follow-up window closed locally at exactly `ms=6000 speech=0 dropped=0 ended=2` with no 13th
  STT upload (`captures=13 uploads=12`). Device returned to `idle`; config remained
  `configured=true`, `silence_ms=1000`, with no `followup_ms` field. Full detail and the
  rejected-iteration record are in
  [the shared 6000 ms report](../docs/shared-followup-6000ms-report.md). Scope limit: the first
  turn was API-triggered rather than wake-word-triggered; wake/chime source was unchanged and its
  original operator acceptance remains, but wake/chime detection was not re-tested here.

Network credentials and secrets must not be written into source files or Git history.
