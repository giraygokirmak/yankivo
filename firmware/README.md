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
  remains open during the STA join); a verified configuration boots STA-only. A service-only save
  on a staged record keeps `complete:false` and is still re-validated in APSTA on the next boot;
  a staged Wi-Fi-only change follows the same APSTA validation as first setup.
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
  generation, free heap, portal asset size, `ota_slot`, `ota_state` and `rollback_possible`.
  It also carries a `wifi_link` object for the associated AP: `valid`, `bssid`, `channel`,
  `rssi`, `phy` (negotiated PHY mode, e.g. `ht20`/`vht20`), `bandwidth_mhz`, `aid`, and the
  session counters `connects`, `disconnects`, `beacon_timeouts`, `last_disconnect_reason`.
  The same link is logged on connect (`STA link: ...`) and on every disconnect (`STA down ...
  bssid=... rssi=... disconnects=...`); `WIFI_EVENT_STA_BEACON_TIMEOUT` increments the beacon
  counter and logs `STA beacon timeout`. TTS provider reads log `TTS-RX: mode=panel|pipeline
  bytes_in=... reads=... read_ms=... read_max_ms=... stalls=... stall_ms=... open_ms=...
  headers_ms=... first_ms=... total_ms=... status=... err=...`, separating a slow/stalled
  provider download from local decode or playback back-pressure.
  No secret or SSID password is returned or logged.
- A failed join keeps the recovery AP and portal open; a successful `GOT_IP` marks the attempt
  generation verified, closes the AP and continues in STA mode. Service-only saves reuse the
  verified Wi-Fi state; changed Wi-Fi credentials are re-validated in APSTA on the next boot.
  Runtime Wi-Fi loss retries with capped exponential backoff and never reopens the AP. Factory
  reset erases the whole `appcfg` namespace, including the `attempt` marker.
- The portal “Cihaz adi” (`wifi.device_name`) value is set on the STA and AP netifs with
  `esp_netif_set_hostname()` before `esp_wifi_start()`, so DHCP advertises it instead of the IDF
  default `espressif`; the same value is used for the mDNS hostname and instance name.
- mDNS advertises the portal (`_http._tcp`) plus an AirPlay 1 (RAOP) speaker
  (`_raop._tcp`, port 5000, instance `AABBCCDDEEFF@<device_name>` where the prefix is the STA
  MAC). AirPlay 2 `_airplay._tcp` and the removed Chromecast `_googlecast._tcp` are not
  advertised. `GET /api/diagnostics` includes an `airplay` object (`receiver_state`, `media_state`,
  `error_code`, `error_detail`, `device_name`, `device_id`, `tcp_ready`, `active`, `parked`,
  `encrypted`, `connections`).

## AirPlay (RAOP, AirPlay 1) receiver

- LAN audio receiver on TCP 5000 (RTSP) plus UDP audio/control/timing sockets, advertised as
  `_raop._tcp`. Supported senders are AirPlay 1/RAOP clients (iOS/macOS AirPlay speaker selection,
  Apple Music/iTunes RAOP, pyatv). Modern AirPlay 2/HomeKit pairing endpoints (`POST /pair-*`,
  `/fp-setup`) are rejected with `unsupported_pairing`; optional AirPlay 1 helpers (`/feedback`,
  `/auth-setup`) are declined without latching an error.
- ANNOUNCE accepts 44.1/48 kHz 16-bit stereo (or mono) ALAC (`a=fmtp:` ALAC config) or
  uncompressed L16 PCM; an L16 `a=rtpmap` wins when both are present (pyatv sends both).
  Encrypted sessions decrypt the 16-byte AES-128-CBC session key with RSAES-OAEP (SHA-1) and a
  static RSA-2048 key; `Apple-Challenge` is answered with a PKCS#1 v1.5 type-1 signature.
  Unsupported codec/rate/encryption parameters are reported as `unsupported_format` /
  `encryption_key` errors in UART logs and the WebUI diagnostics panel.
- `SETUP` still accepts dynamic `control_port`/`timing_port` selection (`interleaved=0-1`) and
  replies with its UDP audio/control/timing ports; the receiver also sends NTP-style timing
  requests to the sender's timing port. `RECORD`, `FLUSH`, `PAUSE`, `SET_PARAMETER`
  (volume/progress) and `GET_PARAMETER` (volume) are handled; `TEARDOWN` and connection loss end
  the session.
- The UDP audio receive path reads full RTP datagrams into `s_udp_pkt` using the buffer
  capacity (`sizeof(s_udp_pkt)`); `sizeof(pkt)` on the pointer was 4 bytes on ESP32 and silently
  truncated every RTP packet below its 12-byte header, so sessions reached `PLAYING` with no
  audio decoded. The session end now logs `AIRPLAY: session stats packets= ignored= frames=` and
  `CAST-PLAY` appends `dma_blocks= pcm_blocks=`, making packet reception, decoding and
  non-silent PCM transmission observable in `/api/logs`.
- The AirPlay audio session starts through `audio_airplay_session_start()`; it only requires
  that no voice/TTS playback owns the speaker (`s_product_playing`) or that the tone worker shut
  down cleanly (`s_tone_worker_shutdown_failed`). The persistent `product_rx` drainer task is
  created by the first playback and stays parked on its command semaphore, so its existence must
  not be treated as "speaker busy": that earlier check returned `audio_busy` on every AirPlay
  session after the first wake/TTS playback. On teardown, `audio_airplay_session_stop()` lets an
  in-flight AirPlay wake capture read return before the RX/TX channels are disabled, so the I2S
  driver no longer logs `i2s_channel_read ... The channel is not enabled` after a sender
  disconnects.
- AirPlay playback is decoupled from UDP reception and made resilient to the Wi-Fi burst
  loss measured on this link. The RTSP/UDP task only decodes into a PSRAM 48 kHz stereo jitter
  ring (`ap_ring_*`, 6 s), while a dedicated TX pacer task (`airplay_tx`, core 1, priority 19)
  owns the blocking `i2s_channel_write()` calls; start is primed with 600 ms of PCM
  (`AP_TX_PRIME_BLOCKS=60`), and an empty ring writes silence so the DMA clock never stops.
  Incoming RTP is fed to a 256-slot RAOP reorder buffer (`airplay_reorder_*` in
  `airplay_proto.c`, 512 KiB in PSRAM): late packets are re-ordered into sequence, missing
  sequence ranges are requested from the sender's control port with a RAOP RESEND
  (`0x80 0xd5`, first missed sequence + up to 8-packet chunks, wait 120 ms, retry 300 ms,
  give up after 1.2 s) and resend packets (`0x56` wrapper on the audio port, `0xd6` on the
  control port) re-enter the same buffer. A sender jump beyond the window drains any playable
  buffered run before skipping, instead of discarding it. The RAOP sequence reorder logic is
  host-tested in `test_airplay_proto.c`.
- Wi-Fi/lwIP buffering: `CONFIG_LWIP_UDP_RECVMBOX_SIZE=48` and
  `CONFIG_LWIP_TCPIP_RECVMBOX_SIZE=128` (the 16-slot default tcpip mailbox is only ~128 ms of
  RAOP audio). The S3 uses `STATIC_RX_BUFFER_NUM=10` and `DYNAMIC_RX_BUFFER_NUM=48` (plus
  `RX_BA_WIN=12`): only ~133 KiB internal RAM is free after boot (AFE/WakeNet reserve the
  rest), and 16 static (~26 KiB) or 64 dynamic (~100 KiB) RX buffers starved the internal
  heap during playback (largest block 55 KB -> 20-31 KB; a 10-turn run dropped a word in one
  turn). The RAOP reorder/resend buffer recovers the remaining AirPlay Wi-Fi bursts; the
  TCP fixes below cover large downloads (`/api/tts-test/request`).
- TCP receive path for large provider downloads (S3, `sdkconfig.defaults.esp32s3`):
  `CONFIG_LWIP_TCP_RECVMBOX_SIZE=32` (was 16; the 32 KiB window is ~27 MSS of 1200 B, and
  `recv_tcp()` returns `ERR_MEM` / stalls the window when the per-socket mailbox is smaller
  than the window), `CONFIG_LWIP_TCP_OOSEQ_MAX_PBUFS=12` (was 4) and
  `CONFIG_LWIP_TCP_SACK_OUT=y` (was off) so out-of-order segments inside the receive window
  are retained and a single lost Wi-Fi frame is repaired by retransmitting only the hole.
  Before these, one loss cascaded into lwIP RTO backoff: a 35 s TTS answer
  (`TTS-RX: bytes_in=2257993 read_ms=263188 read_max_ms=26875 stalls=46 stall_ms=248512
  total_ms=268468`) took 271 s with 13-27 s gaps; after the change the same answer logs
  `read_ms=1024 read_max_ms=2 stalls=0 total_ms=6104` and the client receives 1,692,204 B in
  6.18 s. `TTS-RX` (`mode=panel|pipeline bytes_in reads read_ms read_max_ms stalls stall_ms
  open_ms headers_ms first_ms total_ms status err`) measures only provider read time, never
  playback back-pressure. The session end log includes `ring_underruns`, `resend`, `resend_req`,
  `dup`, `seq_skips`, `skipped`, `wrap_drops`, `clears`, `cleared`, `int_min_free`,
  `int_largest`, `rx_max_gap_us`, `sel_max_us` and `proc_max_us`.
- Priority isolation for the normal voice path: the AirPlay RTSP/UDP task shares core 1 with
  the TTS/AFE pacer (priority 19) and the AirPlay-TX pacer (19). It must not sit at priority 20
  while idle: the original low priority 4 (and a 100 ms select sleep) applies whenever no
  AirPlay session is active; an ANNOUNCE promotes it to 20 and a parked session (voice turn
  while AirPlay is paused) runs at 12, below the TTS pacer. `ap_park_now()` stops the TX pacer
  and releases the audio session before setting `s_parked`, so the wake chime/capture started
  by `airplay_park()` never races an in-flight AirPlay write (`WAKE-TONE start error=259`).
- Same interaction rules as the removed Chromecast receiver: an ANNOUNCE preempts/cancels an
  active turn/STT/LLM/TTS/manual TTS; while AirPlay is playing or connecting, the normal wake
  listener stays off and the AirPlay-time AFE wake listener uses the AirPlay audio as its AEC
  reference. A wake word parks AirPlay (state `PAUSED`, audio session released, buffered PCM
  kept in a PSRAM ring), plays the chime and starts the normal STT/follow-up flow. A spoken
  command ends the AirPlay session (`airplay_request_stop()`/TEARDOWN) and the answer plays
  through the normal TTS path; a silent/aborted turn resumes AirPlay from the paused position.
  The wake task and the AirPlay RTSP/timing tasks use PSRAM stacks so the internal-RAM budget
  still fits the wake/AFE model allocation.

## OTA firmware update and rollback

- The WebUI ends with the `#ota` fieldset ("Yazılım güncelleme (OTA)"), outside the `#settings`
  form. It shows the running slot/version/next slot/slot size from `GET /api/ota/status`, accepts
  a `.bin` file and uploads it with `XMLHttpRequest` (`POST /api/ota`, `Content-Type:
  application/octet-stream`) with upload progress in `#ota-progress` and Turkish error messages in
  `#ota-status`. The upload request is armed with `portal_exclusive_begin()` and `s_lock`, so a
  busy capture/turn/playback returns `409` and an OTA update is refused while the running image is
  still `pending_verify` (`409 pending_verify`).
- `POST /api/ota` requires `application/octet-stream` (`415 invalid_content_type`), a non-empty
  `Content-Length` (`411 empty_body`) and an image that fits the passive slot (`413 too_large`).
  The body is never buffered in RAM: a 4 KiB heap chunk is streamed with `httpd_req_recv()` to
  `esp_ota_write()` using `esp_ota_begin(..., OTA_WITH_SEQUENTIAL_WRITES, ...)`, then ended with
  `esp_ota_end()` and selected with `esp_ota_set_boot_partition()`. Invalid/truncated images abort
  the passive-slot write (`esp_ota_abort()`) and leave the running slot, configuration and test
  records untouched. A successful upload returns `{"saved":true,"slot":"ota_N","bytes":N,
  "restart":true}`; the HTTP worker never resets the device — `main.c` polls
  `portal_ota_take_restart()` and calls `esp_restart()` after the response has drained.
- `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` is enabled. On first boot of an OTA image
  (`ESP_OTA_IMG_PENDING_VERIFY`), `main.c` marks it valid with
  `esp_ota_mark_app_valid_cancel_rollback()` only after portal, turn/WakeNet initialization and
  audio succeed (the embedded-model validation is part of `wake_init()`); a fatal startup failure
  calls `esp_ota_mark_app_invalid_rollback_and_reboot()` when a rollback slot is available.
  `GET /api/diagnostics` adds `ota_slot`, `ota_state` and `rollback_possible`.
- The application image embeds the WakeNet model, so one application OTA updates firmware and
  wake model atomically; there is no separate model upload endpoint or partition. `yankivo.bin`
  with the embedded model is 1,113,296 B (0x10FCD0) and leaves 852,784 B (43%) free in the
  1,966,080 B slot. The update path is unauthenticated trusted-LAN HTTP as before; signed
  firmware/secure boot remain out of scope, and ESP image validation plus rollback apply.

## Portal and configuration

The portal is a single-file inline HTML/CSS/JS document with no CDN, external font or external
script. `firmware/main/CMakeLists.txt` gzip-compresses `portal.html` at configure time
(`portal.html.gz`) and serves it with `Content-Encoding: gzip` to keep the 4 MB OTA image
compact. Re-run CMake configure after HTML edits; keep the source readable and editable.

The main `#settings` form is `novalidate` and no portal input/select/checkbox carries `required`;
browser mandatory warnings are not used. Panel save buttons write only the separate test records
`llmtest`, `ttstest` and `stttest`; they do not update `appcfg`. The main `#save` sends the
complete schema-4 `appcfg` product configuration (`POST /api/config`) only when `appcfg` is
already complete or every service URL/model/voice and Authorization value is ready (open
network may omit a password). Otherwise, including a staged Wi-Fi-only record
(`wifi_ready:true`, `complete:false`) after STA verification where the service fields are only
prefilled from test records, it sends just `{wifi}` to `POST /api/wifi` so changing Wi-Fi or
selecting a scanned network saves without requiring service completion. A Wi-Fi-only update
keeps service fields/secrets (default when staged) and reports `complete:false`/`true`
accordingly; the portal reports the staged Wi-Fi-only save and asks for service settings after
the join. Portal backup/restore is plaintext JSON and can contain service secrets.

Service settings live inside their own test panels: STT fields (`surl`/`smodel`/`sauth`/
`slang`/`stimeout`/`smax`) in `#stt-test`, LLM fields (`lurl`/`lmodel`/`lauth`/`ltimeout`) in
`#llm-test`, and TTS fields (`turl`/`tmodel`/`tauth`/`voice`/`ttimeout`/`speed`/`ttsgain`) in `#tts-test`.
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
- Two-microphone front end: Voice HAT capture uses ESP-SR AFE `MMNR` (mic0=slot 0, mic1=slot 1,
  unused, playback reference) with low-cost AEC (`AEC_MODE_SR_LOW_COST`), low-cost AFE mode
  (`AFE_MODE_LOW_COST`), SE/BSS, VADNet (`vadnet1_medium`) and WebRTC AGC; NSNet2 (`nsnet2`) runs
  as the external noise-suppression stage on the enhanced mono output because the vendor two-mic
  SE path cannot enable internal NS simultaneously. The capture task only converts 10 ms I2S
  blocks into a 2 s PSRAM MMNR ring; a dedicated `afe_work` task (priority 4, core 1, PSRAM stack)
  runs AFE feed/fetch and NSNet2 and yields one tick per 64 ms chunk so the task watchdog is not
  starved. STT capture runs on core 0 at priority 9, wake at priority 10, and the STT uploader at
  priority 7 so the 40 KiB STT ring is always drained. On capture end I2S RX is disabled before
  AFE drain; an RX overflow is reported as `rx_overflow_delta` without failing the capture.
  `AFE-CAP` logs feed/NS max and average durations. The playback reference uses a lightweight
  3:1 decimation instead of the capture FIR so TTS pacing keeps its CPU budget. WakeNet10
  `wn10_alexa` consumes the denoised output. Barge-in remains disabled; the playback-reference
  ring is wired for future barge-in. `sdkconfig.defaults` selects `CONFIG_SR_NSN_NSNET2=y` and
  `CONFIG_SR_VADN_VADNET1_MEDIUM=y` alongside `CONFIG_SR_WN_WN10_ALEXA=y`, and `wake_init()`
  requires all three models in `srmodels.bin`.
- The TTS test record also stores `playback_gain_percent` (integer 50-400, default 100;
  `#ttsgain` in the TTS panel). It is a local Voice HAT output gain applied to every decoded 48 kHz
  stereo frame of the TTS WAV after decode/resampling, before the 32-bit I2S frame is written
  (`ykv_wav_stream_*_gain`). 100 is unity, values above 100 amplify proportionally and saturate
  (clip) to the signed 16-bit range. It affects the TTS panel's Voice HAT stream/replay buttons, the
  device STT->LLM->TTS pipeline and the legacy product turn playback; the TTS request `speed`
  field and provider audio remain unchanged. Old records without the field load as 100; the field is
  visible through GET and plaintext backup/restore.
- Authorization is entered only through the dedicated full `Authorization: <value>` line; custom
  header rows exclude `Authorization` and reject it client-side. An empty replacement value retains
  the stored secret; GET returns header names and configured booleans, never header values. Panel
  saves clear the dedicated password input after success.
- Test records are plaintext JSON blobs in the shared `nvs` partition's `testcfg` namespace
  under keys `llmtest`, `ttstest` and `stttest`, next to `appcfg` and Wi-Fi NVS data; BOOT
  factory reset erases the `testcfg` namespace with `nvs_erase_all` without touching `appcfg` or
  Wi-Fi data. There is no fixed character-count limit on prompts, answers or TTS text: limits come
  from memory/NVS/HTTP budgets (one record fits 24 KiB JSON; `YKV_LLM_TEST_JSON_MAX` and
  `YKV_LLM_TEST_REQUEST_BODY_MAX` are 24 KiB, response buffer 16 KiB, and config/request paths are
  allocation-budgeted). `nvs` is one 128 KiB partition (32 × 4 KiB NVS pages).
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
  `stream:true`, saved model, custom headers and CA bundle validation. It returns `409 sta_down`
  when STA is down and `not_configured` before settings exist. The test-panel reader accepts both
  OpenAI-compatible SSE (`text/event-stream`, `data: {...}` / `data: [DONE]`) and a normal JSON
  completion fallback; SSE is parsed incrementally without retaining the raw stream. Non-2xx
  upstream status is `upstream_status`; malformed 2xx body is `invalid_response`. The panel’s user prompt box is the user message; an optional
  `system_prompt` (`#llm-system`, validated strict UTF-8 with only TAB/LF/CR as C0 controls) is
  stored in `llmtest`, returned by GET (not a secret), and sent as the leading
  `{"role":"system","content":...}` message in the panel request, device STT→LLM→TTS pipeline and
  product `turn.c` path; an empty value sends no system message. `DELETE /api/llm-test/config`
  clears the record without mutating `appcfg`.
- **TTS panel (OpenAI `stream:true`):** `POST /api/tts-test/request` accepts `{"input":"..."}` up to
  the 24 KiB body/heap budget, sends the complete input unchanged in one OpenAI-compatible streaming
  request: `{base_url}/audio/speech` body `{"model":...,"voice":...,"input":...,"response_format":"pcm","stream":true,"sample_rate":24000,"speed":...,"stream_format":"sse"}`
  (custom headers and CA validation; extra saved fields follow the managed ones). The explicit
  `sample_rate` asks OpenAI-compatible servers such as Speaches to resample native Piper rates to
  the 24 kHz the synthetic WAV header declares. The former
  ~180-scalar sentence splitting was retired on
  2026-12-27 because each piece was a separate HTTP request and the provider's 0.5-2.4 s
  time-to-first-byte per piece drained the playback ring and stuttered long answers; there is still
  no piece-count or character cap beyond the request/heap budget and provider-specific text
  guidance belongs in the LLM system prompt. With `stream_format:"sse"` the provider answers with
  `Content-Type: text/event-stream`: `speech.audio.delta` events carry base64 PCM16 LE mono 24 kHz
  in `audio`, ended by `speech.audio.done` (no `[DONE]`). The parser decodes base64 incrementally
  without retaining the audio line. A raw `audio/pcm` body, or a RIFF/WAVE body from a provider that
  ignores the streaming format, is accepted too. The device wraps the decoded/raw PCM in
  one synthetic unknown-length WAV header (fmt 24 kHz mono 16-bit, RIFF/data sizes 0xFFFFFFFF) and
  forwards every chunk immediately through `httpd_resp_send_chunk` without retaining the full audio
  in RAM. Non-2xx is `upstream_status`; a 2xx body before audio or an invalid WAV/format is
  `invalid_response`; errors before streaming are JSON and failures after streaming start deliver
  the already-arrived audio. The LLM panel can copy its response into the TTS input. In the browser
  the same stream is decoded and scheduled immediately as Web Audio PCM (not after the full blob);
  the patched WAV blob is retained for replay and validated before creating the audio element. The
  panel's **Voice HAT'e akıştan oynat** button posts `{"input":"..."}` to
  `POST /api/tts-test/play-request`; the device runs the same streaming ring/real-time player as the
  STT->LLM->TTS pipeline and returns JSON after playback. The **Voice HAT'ten oynat** replay button
  still uploads the completed WAV to `POST /api/tts-test/play`; the device validates/decodes
  incrementally, converts to 48 kHz 32-bit stereo I2S and plays through the MAX98357 amplifier via
  `audio_playback_start/write/finish`; both HAT paths apply the saved `ttstest`
  `playback_gain_percent` while decoding. `audio_init()` does not require the 192 KiB capture arena for
  playback to succeed; capture/turn remain gated when that allocation is unavailable. Manual
  `POST /api/tts-test/play` and `play-request` do not open an automatic follow-up conversation.
- **STT panel:** `POST /api/stt-test/request` accepts raw `audio/wav` (44 bytes to 1 MiB), validates
  the RIFF/WAVE prefix and streams the WAV in 2048-byte chunks as multipart `form-data` to
  `{base_url}/audio/transcriptions` (`model`, `language`, `response_format=json`,
  `temperature=0`, `stream=true`, file `turn.wav`) without buffering the full recording in RAM; the
  provider may answer as SSE (`transcript.text.delta` / `transcript.text.done` / `[DONE]`) or JSON
  fallback, and the JSON `text`
  field is normalized to one generic safe UTF-8 line (invalid bytes, controls and invisible format
  characters dropped, whitespace collapsed) and returned as `{"ok":true,"status":200,"text":"..."}`
  with printable content unchanged. Error mapping matches the other panels
  (`sta_down`, `not_configured`, `upstream_status`, `invalid_response`, `request_failed`, plus
  `invalid_wav`, `too_large`). In the browser, `MediaRecorder` plus Web Audio converts microphone
  audio to 16 kHz mono 16-bit WAV (max 30 s); `getUserMedia` requires a secure context (HTTPS or
  localhost), so the plain-HTTP LAN portal reports that limitation instead of recording.

- **Early STT→LLM→TTS streaming (device pipeline):** the STT SSE delta callback opens the LLM
  `stream:true` request body (chunked `Transfer-Encoding`) on the first transcript delta and appends
  each escaped delta; after STT the final JSON tail is sent and the LLM SSE response is read. The
  first LLM content delta opens the TTS `stream:true`/`stream_format:"sse"` request body and appends
  the escaped answer; after the LLM SSE ends the TTS tail is sent and the existing Synthetic WAV +
  real-time PSRAM ring path plays its `speech.audio.delta` audio. The early LLM body is reused only
  when its raw deltas match the published hygienic transcript byte-for-byte; otherwise the early
  connection is closed and one normal LLM request is sent. Providers that only produce output after
  the complete request body receive that body at that point; the gain is connection/socket setup
  overlap on the first delta. A non-SSE JSON LLM fallback feeds the complete answer to TTS before
  the TTS tail. The TTS stage remains the existing ring/prime/`audio_playback_finish` path, and
  `PIPE: done` follows the same successful playback/done ordering.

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
- While a follow-up waits for speech, the upload worker keeps a bounded pre-roll and trims only
  older leading silence from the STT ring. The ring is a PSRAM-first CPU-only bulk buffer
  (`memory_plan.h`, 128 KiB preferred candidate from `{131072, 98304, 81920, 65536, 49152,
  40960}`, chosen from free PSRAM minus a 256 KiB reserve, retrying a smaller step when ring/task
  creation fails); the upload worker's 12 KiB stack and the HTTP client buffers stay in internal
  SRAM. The pre-roll is capped at the 40 KiB contract (`STT_RECORD_FOLLOWUP_PREROLL_BYTES`,
  1152 ms) even with the larger PSRAM ring: uploading seconds of leading silence made the `manas`
  STT provider drop the first word. The trim keeps the capped pre-roll plus any unconfirmed active
  blocks. After speech is accepted no PCM is trimmed and the provider receives the complete
  recording. `captured` reports retained/uploaded PCM; `ms` reports elapsed observation time; the
  silent 6000 ms window reports `dropped=0`.
- The former separate `followup_ms` parameter is removed from the model, getter, default/range
  macros, panel input and serialized output. One narrow read-only stored/backup import discards a
  single valid old `followup_ms` (0–15000); duplicate, wrong-type or out-of-range legacy values are
  rejected, and a new panel POST rejects the field. Other stored settings and the outer `appcfg`
  schema are unchanged.

## Transport, playback and build limits

- Streaming upstream responses require the lwIP tuning in `firmware/sdkconfig.defaults`:
  `CONFIG_LWIP_TCP_SND_BUF_DEFAULT` and `CONFIG_LWIP_TCP_WND_DEFAULT` are 16384,
  `CONFIG_LWIP_TCP_RECVMBOX_SIZE` is 16, `CONFIG_ESP_WIFI_DYNAMIC_RX_BUFFER_NUM` is 16,
  `CONFIG_LWIP_TCP_MSS` is 1200 (smaller segments limit loss per dropped packet on the weak
  2.4 GHz link) and `CONFIG_LWIP_TCP_RTO_TIME` is 500 (faster recovery from dropped segments),
  TTS writes are coalesced to 4096-byte chunks with `TCP_NODELAY`, `httpd.max_open_sockets` is 4,
  `CONFIG_LWIP_MAX_SOCKETS` is 10, and Wi-Fi modem power save is disabled
  (`esp_wifi_set_ps(WIFI_PS_NONE)`) on this mains-powered device. Raising the TCP window/mailbox
  beyond these values caused downstream chunk sends to fail; keep the committed values.
- The streamed answer pipeline decodes/plays on a dedicated task (`ykv_pipeplay`, core 1,
  priority 19, stack 5120) and the manual TTS player uses `ykv_ttsdec` with the same pinning; the
  full-duplex RX drainer (`product_rx`) is pinned to core 0, priority 20. The raw provider-stream
  answer ring is a segmented ring of independent 16 KiB blocks in PSRAM (up to 128 blocks =
  2 MiB, ~43 s of 24 kHz mono PCM16; 256 KiB PSRAM reserve). It falls back to the original
  internal-RAM 4 KiB blocks (4-24 blocks, 16-96 KiB) with a 24 KiB reserve
  (`PIPELINE_TTS_HEAP_RESERVE_BYTES`) only when PSRAM is unavailable, so a fragmented largest free
  block cannot shrink the provider/TLS stall cushion; a single contiguous stream buffer fell back
  to 32 KiB (~0.7 s) when the largest block was 40 KiB and a 0.5-0.7 s provider pause drained it.
  The ring/handles are published before the priority-19 decode/playback task is created. With the
  OpenAI PCM stream the player primes only an 8 KiB (~170 ms at 24 kHz mono) initial cushion before
  the first sample plays, then keeps filling the ring behind playback; short answers smaller than
  the cushion start at EOF. The decode loop exits promptly at EOF (0/5 ms receive slices) so the TX
  completion queue is not left idle-filled for a final flush write. Telemetry:
  `PIPE: tts-ring bytes= psram= free= largest=`, `PIPE: play-feed ring= prime_ms= feed_wait_ms=
  feed_wait_n= feed_block_ms= feed_block_n=`, and `TTS-PLAY: ms= dma_ovf= dma_active= result=`
  (`dma_ovf` counts all TX pointer-queue evictions including idle silence; `dma_active` counts
  only those inside an active `i2s_channel_write`).

## Memory plan (N16R8 internal SRAM vs 8 MiB PSRAM)

`firmware/main/memory_plan.c` is the single allocation policy for the N16R8 board:

- **Internal SRAM** is reserved for DMA-visible buffers (I2S TX/RX blocks, Wi-Fi/lwIP buffers),
  task stacks that call NVS/flash code (main loop, HTTP server, STT/TTS workers) and small hot
  state. `CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y` plus `EXT_RAM_BSS_ATTR` keeps the large
  AirPlay static buffers (`s_stream`, `s_clients`, UDP/RTSP response and request scratch),
  `audio_product.c` `s_ref_ring` and `audio_thinking.c` `s_thinking` in PSRAM BSS, so internal
  DRAM BSS drops to ~45 KiB and the internal heap starts with room for the AFE/WakeNet model.
- **PSRAM-first bulk CPU buffers** use `memory_plan_alloc(..., MEMORY_PLAN_PSRAM_PREFERRED)` with
  an internal fallback: the STT capture ring (128 KiB), both TTS jitter rings (2 MiB segmented
  blocks), the 16 KiB transcript/answer/text buffers, HTTP request/response bodies, the early
  LLM transcript copy, the legacy 192 KiB capture arena (`audio.c`) and AirPlay PCM/ring buffers.
  `MEMORY_PLAN_PSRAM_ONLY` is used where the caller tracks/reports "in PSRAM" itself.
- `memory_plan_stats()` / `memory_plan_log("stage")` expose `internal_free`, `internal_largest`,
  `psram_free`, `psram_largest`, `total_free`; boot/audio-init/portal-wake-init and every STT ring
  start log `MEM <stage>: ...`. `/api/diagnostics` includes the same counters in a `memory`
  object, and `free_heap` remains the total `MALLOC_CAP_8BIT` free size.
- **STT budget** (`stt_budget.h`, `stt_budget.c`): 25% of the free heap sampled at session start,
  capped at 30 seconds of 16 kHz mono PCM16 (44 + 3000 x 320 = 960,044 bytes), rounded down to
  whole 10 ms blocks. It is a session allowance, never a preallocation; the 128 KiB PSRAM ring
  streams the upload. On N16R8 the 25% value exceeds the cap, so normal sessions log
  `STT-REC: budget free=... pct=25 wav=960044 ms=30000`.
- Current partition layout (`n16r8` branch, 16 MB flash): single `nvs` `0x9000`/`0x20000`
  (128 KiB, 32 NVS pages), `otadata` `0x29000`/0x2000, `phy_init` `0x2B000`/0x1000, `ota_0`
  `0x30000`/0x7E0000 and `ota_1` `0x810000`/`0x7E0000` (7.875 MiB each), with no `factory`,
  `model` or `nvs_test` partition. The selected WakeNet `srmodels.bin` (757,473 B, `wn10_alexa`)
  is packed at build time and embedded in the application image (`.rodata`/DROM, symbols
  `_binary_srmodels_bin_start`/`_end`); `wake_init()` uses `srmodel_load()` and no model partition
  exists. A full layout flash (`erase_flash`, bootloader `0x0` for ESP32-S3, partition table
  `0x8000`, `otadata` `0x29000`, app `0x30000`, `--flash_size 16MB`) is required once on migration;
  subsequent updates use `POST /api/ota`.
- ESP32-S3-DevKitC-1 N16R8 port (`n16r8`): pins BCLK/ LRCLK/DOUT/DIN/AMP_ENABLE = GPIO15/16/17/18/21
  (`hardware/esp32-s3-devkitc-1-n16r8.md`), 16 MB flash, Octal PSRAM 80 MHz,
  `sdkconfig.defaults.esp32s3` sets `CONFIG_MBEDTLS_HARDWARE_AES=n` to avoid an IDF v5.4.1
  AES-DMA lockup in WPA EAPOL handling; ESP-SR's WakeNet10 loader still calls
  `esp_aes_crypt_ctr` directly, so S3 links `-Wl,--wrap=esp_aes_crypt_ctr`
  (`esp_aes_soft_compat.c`, software mbedTLS CTR) to avoid the same lockup during model
  decryption, and the PSRAM-less ESP32 wake wrappers are compiled only for `esp32`. `esp_system`, `esp_hw_support`, `esp_mm` are non-LTO on S3 for the local
  `DRAM_CONST_ATTR` patch. S3 build: `yankivo.bin` 1,374,xxx B, slot 8,257,536 B (83% free). `POST /api/tts-test/play` passes WAV bytes through up to a 2 MiB PSRAM
  ring (`TTS_PLAY_PREFERRED_RING_BYTES`, candidates down to 32 KiB when PSRAM is unavailable)
  filled in 4 KiB chunks (`TTS_PLAY_RX_CHUNK`); a dedicated decode task (`ykv_ttsdec`, core 1,
  priority 19, stack 5120, `YKV_TTS_DECODE_BUFFER_BYTES` 1024) primes only an 8 KiB initial
  cushion (`TTS_PLAY_PRIME_BYTES`) while the ring keeps filling behind playback (or the full WAV
  when shorter), then decodes and writes synchronously via `audio_playback_write` (no second PCM
  ring/worker).
  The ring storage is a CPU-only jitter buffer, so it is allocated from PSRAM first
  (`heap_caps_malloc(MALLOC_CAP_SPIRAM)`, then internal RAM as fallback) and wrapped in a static
  stream buffer (`xStreamBufferCreateStatic` + caller-owned `StaticStreamBuffer_t`). Earlier
  `xStreamBufferCreate()` went through FreeRTOS `pvPortMalloc()`, which on ESP-IDF only serves
  internal RAM: once Wi-Fi/TLS/STT fragmented internal RAM below 32 KiB the endpoint failed with
  `503 {"error":"memory"}` (log `TTS-PLAY-ALLOC: ... ring=0`) even though megabytes of PSRAM were
  free. `TTS-PLAY-ALLOC` logs the chosen ring capacity, whether it is in PSRAM, and the internal
  and PSRAM heap state. `audio_playback_finish` logs
  `TTS-PLAY: ms=<wall> dma_ovf=<all events> dma_active=<active-write events> result=<err>
  dma_blocks=<TX DMA blocks> pcm_blocks=<non-zero PCM blocks> pad_high=<mask> pad_low=<mask>
  amp_high=<0|1> amp_low=<0|1>`, sampling both overflow counters before `product_stop_audio` so
  idle silent-descriptor evictions during teardown are not counted as active-write overruns. The
  pad mask bits are BCLK/LRCLK/DOUT; both levels on all three (`pad_high=7 pad_low=7`) with
  `amp_high=1` and non-zero `pcm_blocks` show the firmware is driving clocks, data and AMP_ENABLE,
  but they are software pad observations only, not voltage or acoustic proof.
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

## Onboard RGB status LED

The ESP32-S3-DevKitC-1 onboard addressable RGB LED (WS2812-compatible, GRB wire order) is
driven through the RMT peripheral on **both** revision pins at once: GPIO38 (v1.1 board) and
GPIO48 (first revision). The unused pin is a free header pin on the other revision, so the same
image works on either board without a build option. The transmitter uses 10 MHz ticks (T0H 0.3 us,
T0L 0.9 us, T1H 0.9 us, T1L 0.3 us) and ends each frame with a 50 us low reset; the unused RMT
channel, encoder and 25-symbol stack frame are released or small enough to fit the dedicated
`status_led` task (3 KiB stack, 20 ms period, priority 4).

Priority and documented pattern vocabulary (`status_led_pattern.c` is pure and host-tested):

| Priority | State | Pattern |
| --- | --- | --- |
| 1 | Setup AP open (`setup_ap`) | **Orange blink** (`255,128,0`), 500 ms on / 500 ms off, whenever the `yankivo-setup` AP is broadcasting (initial setup, unverified or failed Wi-Fi join while the recovery AP stays open). It applies in every other condition. |
| 2 | Error (`error`) | **Solid red** (`255,0,0`), latched until the next successful turn completion, accepted wake or Wi-Fi reconnect (fatal startup errors stay red until restart). Raised by STT/LLM/TTS/pipeline failures, product turn failures, Wi-Fi initialization/audio startup failure, and STA disconnects. Cleared by a successful allocator/redirect/gateway completion. |
| 3 | Active turn processing (`processing`) | **Rainbow pulse**: full RGB hue cycle every 2.4 s with a 0.8 s brightness pulse (0 -> 255 -> 0), updated every 20 ms. Starts when accepted speech capture ends and the turn enters STT/LLM/thinking/TTS processing; it is independent of `ykv_thinking_active()` so it continues through TTS playback end (`pipeline_tts_start()` / `PIPE: done` do not stop it). It ends at the follow-up listening window, a silent/no-speech turn close, user Stop, an error or AirPlay preemption. |
| 4 | Listening (`listening`) | **Solid green** (`0,255,0`) while user speech is being captured for STT: the wake/initial capture (after the acceptance cue finishes) and the post-playback follow-up listening window (after successful playback teardown) until speech is accepted, the user stops, or the 6000 ms no-speech window closes silently. |
| 5 | Wi-Fi connected acknowledgement (`wifi_connected_ack`) | **Solid green** (`0,255,0`) for 1 s once when the saved Wi-Fi association obtains an IP (`IP_EVENT_STA_GOT_IP`), then off/normal state. |
| 6 | Wi-Fi connecting (`wifi_connecting`) | **Blue blink** (`0,0,255`), 500 ms on / 500 ms off, while a saved Wi-Fi target exists but is not connected yet (initial boot join, retry, runtime loss). Ends when connected (green ack) or when the setup AP opens (orange blink wins). |
| 7 | Idle (`off`) | **Off**: Wi-Fi connected idle, boot before configuration evaluation, unconfigured/failed startup. Wi-Fi readiness is not shown while idle. |

The LED driver logs each mode transition (`STATUS-LED: mode=...`) and its initialization
(`STATUS-LED: onboard RGB ready gpio=38,48 channels=2`) for serial evidence. Direct visual color
verification remains an operator observation.

## Retained diagnostics and evidence limits

The retained H1 bridge tools (`tools/h1_bridge.py`, bounded `YKH+0x01` USB records) and host tests
under `tools/host-test/` are development diagnostics, not the product network protocol or proof of
physical microphone/speaker operation. Host or build checks must not be relabelled as physical,
serial, acoustic or end-to-end acceptance. See [H1 diagnostic framing](../docs/h1-serial-diagnostics.md)
and the [H1 evidence summary](../docs/h1-evidence-summary.md) for the historical diagnostic record
and its limits. The status LED mode log is software evidence; the live green/red/rainbow/blue/orange
observations are operator observations and are not relabelled as calibrated optical or electrical
measurements.
