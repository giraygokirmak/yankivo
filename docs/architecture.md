# Yankivo deployed architecture

**Physical product accepted 2026-12-25; firmware baseline `da5d51d`.** The end user has tested and
accepted the complete end-to-end device. The [acceptance record](product-acceptance.md) is the
current status authority. Older v1.3 Python/Protocol A architecture and the v1.4 `oc.*`
Gateway-agent contract are superseded. The working OpenClaw HTTP client integration described here
is not that retired custom Gateway contract.

## Phase 1 topology

```text
Google AIY Voice HAT V1 microphone
                │ I2S (Philips, 48 kHz, stereo 32-bit slots)
                ▼
ESP32-WROOM / NodeMCU-32S firmware
                │ select slot, high-word PCM conversion / 3:1 sample selection
                │ direct WakeNet9s at 16 kHz, half duplex without AEC/barge-in
                │ “Hi, Jason” wake -> 120 ms acknowledgement -> capture
                ├── STT: HTTP(S) {base_url}/audio/transcriptions
                │           │ streamed multipart PCM16 mono WAV
                │           ▼
                │       transcribed text
                │           │
                │           ▼
                │ OpenClaw: HTTP(S) {base_url}/chat/completions, non-streaming
                │           │ configured model/messages, optional user field
                │           ▼
                │ TTS: HTTP(S) {base_url}/audio/speech
                │           │ bounded streaming WAV parse and sample conversion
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
HTTPS URL.

## Audio, wake and control

The Voice HAT format is 48 kHz stereo 32-bit Philips/MSB slots. The deployed wake/record path uses
slot 0, keeps the high PCM word and selects each third 48 kHz frame for 16 kHz mono PCM. This
simple sample-selection route is distinct from the host-tested 36-tap FIR + 3:1 decimator in
`audio_dsp.c`; that helper is not represented as the active production filter.

The pre-trained ESP-SR WakeNet9s `wn9s_hijason` model is packaged with the firmware and confirms
both model and phrase at runtime. The ESP32 has no PSRAM; the listener drives WakeNet directly
without the PSRAM-requiring AFE pipeline. It accumulates 10 ms capture blocks into the model's
runtime chunks. Detection leads to the wake-only acknowledgement cue and then Voice HAT capture.
Microphone/wake ownership is released and restored around STT/LLM/TTS processing, playback,
configuration and backup/restore. Continuous listening is suspended during playback and processing.

Every request, timeout, cancellation and recovery operation preserves bounded storage and amplifier
safety. MAX98357A enable is requested low during boot, faults, reconfiguration and unpowered reset.
Only one approved 5 V/USB source is used; `SPKR_L-` must never be grounded.

## Retained diagnostics versus current status

`tools/h1_bridge.py` and the bounded `YKH+0x01` USB records are retained development diagnostics,
not a product network protocol. Host self-tests may establish parser behavior only. Labels
`SERIAL-HIL`, `ACOUSTIC`, `NETWORK-HIL` and `REAL-UPSTREAM` preserve the original evidence class;
a host/build result is not relabelled as a physical test. The end user's 2026-12-25 physical
acceptance is separately recorded and supersedes older non-execution status for the named flows.

See [final product acceptance](product-acceptance.md), [test plan](test-plan.md), and
[H1 diagnostic framing](h1-serial-diagnostics.md). No middleware must be installed to deploy the
Yankivo device; an external OpenClaw service must be reachable through its configured HTTP base URL.
