# Yankivo deployed architecture

The [acceptance record](product-acceptance.md) is the current product status authority. Older
v1.3 Python/Protocol A architecture and the v1.4 `oc.*` Gateway-agent contract are superseded. The
OpenClaw HTTP client integration described here is not that retired custom Gateway contract.

## Phase 1 topology

```text
Google AIY Voice HAT V1 microphone
                │ I2S (Philips, 48 kHz, stereo 32-bit slots)
                ▼
ESP32-WROOM / NodeMCU-32S firmware
                │ select slot, 36-tap FIR + 3:1 decimation (<<16 S16-high-word scale)
                │ direct WakeNet10 at 16 kHz, half duplex without AEC/barge-in
                │ “Alexa” wake -> 120 ms acknowledgement -> capture
                ├── STT: HTTP(S) {base_url}/audio/transcriptions
                │           │ streamed multipart PCM16 mono WAV
                │           ▼
                │       transcribed text
                │           │
                │           ▼
                │ OpenClaw: HTTP(S) {base_url}/chat/completions, non-streaming
                │           │ configured model/messages, optional user field
                │           ▼
                │ TTS: HTTP(S) {base_url}/audio/speech (OpenAI stream:true, PCM)
                │           │ streaming raw PCM wrapped in a WAV header, sample conversion
                └───────────┘
                            ▼ I2S to MAX98357A, then BTL speaker
```

The STT, OpenClaw and TTS clients live in the firmware. Those services are external dependencies,
not repository backends. Yankivo adds no database, companion daemon, cloud proxy, custom gateway,
Python runtime service or Protocol A relay. Sequentially used upstream connections fit the WROOM
memory model. OpenClaw is consumed through its actual `/v1/chat/completions` API, not bundled as a
Gateway process or plugin.

Normal wake/panel operation uses independently stored `stttest`, `llmtest` and `ttstest` records.
The LLM record can provide the system prompt and extra JSON fields, including OpenClaw `user`.
The full schema-4 `appcfg` product path uses `turn.c`; its `POST /api/turn` development trigger
requires complete product configuration. These configured paths both belong to the accepted
implementation; saving a test-panel record is not an `appcfg` save.

## Device configuration and local networking

Connection settings, SSID/password, endpoints, provider/model/voice selections and provider secrets
are stored in NVS and backed up/restored through the tested portal operation. Values are redacted
from read APIs and logs. An open provisioning/retry AP exists initially, after an unsuccessful
configuration attempt and after BOOT30 factory reset. Normal operation uses STA, mDNS and the
plain-HTTP settings portal. Wake requires STA, synchronized time and the applicable valid settings;
no new turn starts while the link/time prerequisites or audio ownership rules block it.

Accepted local-portal authentication/CSRF and physical flash-read limitations do not permit secret
exposure in logs or reports. HTTPS upstreams use certificate-validated ESP-IDF clients. Explicitly
configured plain-HTTP development/LAN service URLs are supported without silently downgrading an
HTTPS URL. The main portal save writes the complete `appcfg` through `POST /api/config` only when
the record is already complete or all STT/LLM/TTS appcfg fields are ready; on a staged
Wi-Fi-only record (`complete:false`) an edit limited to Wi-Fi/device fields is saved through
`POST /api/wifi` with just `{wifi}`, preserving service defaults and the staged completeness.

## Audio, wake and control

The Voice HAT format is 48 kHz stereo 32-bit Philips/MSB slots. The production capture path
(`audio_product.c` -> `audio_dsp_convert_slot_s32()`) keeps one 288-byte converter per session and
runs the shared 36-tap Q15 symmetric FIR + 3:1 decimation loop on each selected slot. Wake, STT and
legacy product turns use the two-microphone AFE path (`audio_product_capture_afe_pcm()`): slot 0 is
mic0, slot 1 is mic1, and the finished I2S TX playback stream is decimated into a playback-reference
ring (empty/zero during capture-only half-duplex sessions; populated from the real TX stream for the
future barge-in path). Input is treated as signed PCM16 in bits 31:16 (`pcm16 << 16`), clipped to
+/-2147418112, and converted with the documented rounded `/2^31` single-slot scale contract. The
~17.5-sample (~0.36 ms) group delay and initial startup attenuation are documented and not
compensated. The legacy stereo host API remains a thin wrapper over the same loop and uses the
equal-weight `/2^32` stereo average. Measurements are software evidence only; see
[audio measurements](capture-dsp-measurements.md).

The two-mic front end uses ESP-SR AFE `MMNR` (mic0, mic1, unused, playback reference) at 16 kHz with
low-cost AEC (`AEC_MODE_SR_LOW_COST`, `AFE_MODE_LOW_COST`), SE/BSS, VADNet (`vadnet1_medium`) and WebRTC AGC. ESP-SR's two-mic SE path
cannot enable its internal NS at the same time (`afe_config_check()` clears `ns_init` when
`se_init` is set), so `nsnet2` runs as the external NS stage on the AFE enhanced mono output before
STT and external WakeNet10. The wake listener and STT recorder create a per-session AFE + NSNet2
session; no AFE ring or model is shared between sessions. Barge-in remains disabled by product
policy (`wake_ready()`/`turn_is_busy()` gates), while AEC reference and the MMNR contract are always
present so barge-in can be enabled without changing the audio front end. The AFE feed/fetch sizes on
the N16R8 are 1024/512 samples (64/32 ms); NSNet2 is 512 samples (32 ms). The capture loop only
converts 10 ms I2S blocks into a 2 s PSRAM MMNR ring; a dedicated `afe_work` task (priority 4,
core 1, PSRAM stack) feeds AFE and runs NSNet2, yielding a tick per 64 ms chunk. STT capture
(priority 9, core 0) and wake (priority 10, core 0) outrank Wi-Fi; the STT uploader runs at
priority 7 so the 40 KiB ring is drained. On completion I2S RX is disabled before AFE drain,
and an RX overflow is logged (`rx_overflow_delta`) without failing the capture. The playback
reference is a lightweight 3:1 decimation of the TX stream, not the capture FIR.

The pre-trained ESP-SR WakeNet10 `wn10_alexa` model plus `vadnet1_medium` and `nsnet2` are packed
into `srmodels.bin` at build time and embedded in the application image (`.rodata`/DROM);
`wake_init()` loads them with `srmodel_load()` and there is no model partition. It validates all
three model names and confirms the WakeNet phrase at runtime. WakeNet10 consumes the denoised
16 kHz mono AFE output and accumulates 10 ms capture blocks into its runtime chunks. Detection
leads to the wake-only acknowledgement cue and then Voice HAT capture.
The acknowledgement cue is played before the heap-aware STT ring is sized so the persistent RX
drain task is accounted for; the capture ring is chosen from the current heap, the answer ring is
built from 4 KiB segments sized from free heap so fragmentation cannot shrink the provider-stall
cushion, the complete answer is fetched as one OpenAI-compatible streaming TTS request
(`response_format:"pcm"`, `stream:true`, `sample_rate:24000`, `stream_format:"sse"`; no sentence-piece HTTP boundaries), SSE base64 PCM is decoded into the same streaming WAV path;
one streaming WAV header for the existing incremental decoder, playback starts after a short 8 KiB
cushion while the ring keeps filling, and decode/playback runs on a pinned core-1 task above the
network priorities. The `ttstest` panel's `playback_gain_percent` (50-400, default 100) applies a
local proportional gain to every decoded 48 kHz stereo frame on the Voice HAT output path, saturating
at the signed 16-bit range; the provider request's speed field is unchanged (see
`firmware/README.md` and [audio measurements](capture-dsp-measurements.md)).
The device pipeline opens the LLM request body on the first STT SSE delta and the TTS request body on
the first LLM content delta (chunked SSE request bodies; final tails sent before reading each response).
Microphone/wake ownership is released and restored around STT/LLM/TTS processing, playback,
configuration and backup/restore. Continuous listening is suspended during playback and processing.

Onboard status indication uses the ESP32-S3-DevKitC-1 addressable RGB LED (WS2812-compatible via
RMT on GPIO38 v1.1 and GPIO48 first revision, both driven): orange blink whenever the
`yankivo-setup` AP is open, solid red latched for errors, rainbow pulse while the accepted turn is
processed through STT/LLM/thinking/TTS playback until the follow-up listening window or a silent
turn close, solid green while user speech is captured for STT (wake/initial listening after the
acceptance cue and the post-playback follow-up listening window), blue blink while a saved Wi-Fi
target is connecting, a one-shot 1 s solid green acknowledgement after the connection obtains an
IP, and off while idle (Wi-Fi readiness is not shown while idle; see `firmware/README.md`).

Every request, timeout, cancellation and recovery operation preserves bounded storage and amplifier
safety. MAX98357A enable is requested low during boot, faults, reconfiguration and unpowered reset.
Only one approved 5 V/USB source is used; `SPKR_L-` must never be grounded.

## Flash layout, NVS and OTA

The 4 MB flash layout is a single 128 KiB `nvs` partition (`appcfg`, `testcfg`, Wi-Fi driver data),
`otadata`, `phy_init`, two 1.875 MiB application slots (`ota_0` at `0x30000`, `ota_1` at
`0x210000`) and no `factory`, `model` or `nvs_test` partition. Test-panel records live in the
`testcfg` namespace of the shared NVS; factory reset clears `appcfg` and `testcfg` separately with
`nvs_erase_all`. The selected WakeNet model is embedded in the application image, so firmware and
wake model are versioned and updated together by `POST /api/ota` (raw `application/octet-stream`
streamed in 4 KiB chunks to the passive slot). Bootloader rollback (`BOOTLOADER_APP_ROLLBACK_ENABLE`)
keeps the previous slot valid until `main.c` confirms portal, turn/WakeNet and audio startup of a
`pending_verify` image; a failed image rolls back. OTA never buffers the image in RAM and stops
portal capture/turn/playback through the existing exclusive guard. Signed images/secure boot and
portal authentication are out of scope for the accepted trusted-LAN threat model.

## Retained diagnostics versus current status

`tools/h1_bridge.py` and the bounded `YKH+0x01` USB records are retained development diagnostics,
not a product network protocol. Host self-tests may establish parser behavior only. Labels
`SERIAL-HIL`, `ACOUSTIC`, `NETWORK-HIL` and `REAL-UPSTREAM` preserve the original evidence class;
a host/build result is not relabelled as a physical test. Product acceptance is separately
recorded in the [acceptance record](product-acceptance.md).

See [final product acceptance](product-acceptance.md), [test plan](test-plan.md), and
[H1 diagnostic framing](h1-serial-diagnostics.md). No middleware must be installed to deploy the
Yankivo device; an external OpenClaw service must be reachable through its configured HTTP base URL.
