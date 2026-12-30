# Yankivo

<div align="center">
  <img src="assets/brand/yankivo-logo.svg" alt="Yankivo" width="760">

  **An ESP32-WROOM voice interface for OpenClaw**

  Listen. Think. Echo.
</div>

## Product status

Yankivo is a working, physically accepted ESP32-WROOM/NodeMCU-32S voice device with a Google AIY
Voice HAT V1. The accepted flow is:

```text
“Alexa” wake (ESP-SR WakeNet10 `wn10_alexa`) -> acknowledgement cue -> Voice HAT capture -> configured STT
 -> OpenClaw /v1/chat/completions -> configured TTS -> Voice HAT playback
 -> idle/listening again
```

The current acceptance disposition and scope are recorded in
[docs/product-acceptance.md](docs/product-acceptance.md). **The sole tracked product-risk
follow-up is that Wi-Fi and provider credentials are stored in NVS as unencrypted plaintext.**
Physical extraction can recover them; encryption is not implemented.

## Operational contract

- Wake is available only while Wi-Fi and time are ready and no capture, upstream processing,
  playback, configuration or backup operation owns the device.
- The 120 ms acknowledgement cue plays only for an accepted wake start, before capture. Panel
  starts, rejected starts and manual playback do not emit it.
- Capture uses Voice HAT I2S slot 0. Speech ends after the configured `silence_ms` (default
  600 ms, accepted range 300–2000 ms) or an explicit Stop, subject to the maximum capture bound.
- Successful physical TTS playback teardown immediately opens a follow-up microphone window
  without another wake phrase or chime. The first turn and every follow-up share the same
  **6000 ms** no-speech rule, inclusive of microphone warm-up; there is no separate adjustable
  follow-up timeout or disabled mode.
- If speech starts during that window, it runs through the same STT → LLM → TTS chain and a
  successful answer renews the follow-up window. If no speech starts during the 6000 ms, the
  session closes locally without an STT request.
- `POST /api/tts-test/play` is a manual test playback; it does not open an automatic follow-up.
- The STT test panel shares the same capture and downstream chain. Manual Stop closes the
  follow-up session locally.
- HTTP is supported for configured LAN/development services; HTTPS uses certificate validation.
  No host Python process or custom Yankivo backend is required for normal operation.

## Using the device

1. Join `yankivo-setup` on an unconfigured device and save Wi-Fi through the portal. A verified
   configuration boots in STA mode; the portal is then reachable by its assigned IP or
   `http://yankivo.local` on the trusted LAN.
2. Save service settings in the STT, LLM and TTS test panels: base URL ending in `/v1`, model,
   Authorization and required fields. Wake-driven use requires a valid STT record and uses the
   saved LLM/TTS test settings. OpenClaw may use an optional top-level `user` field in saved JSON
   extras.
3. The main `#settings` form saves the separate schema-4 `appcfg` product configuration used by
   `turn.c` and `POST /api/turn`. Panel saves do not fill `appcfg`; save the full main settings
   separately if that path is needed.
4. Say **“Alexa”**, wait for the cue and speak. Recording ends on silence or Stop, then
   STT → LLM → TTS runs automatically. A thinking/heartbeat prompt may play while waiting.
   Microphone and wake listening stay disabled until playback teardown; speaking during the
   shared 6000 ms follow-up window continues the conversation without another wake/chime.
5. The STT panel’s device-record button starts the same capture/downstream flow without a wake
   phrase. Portal backup/restore is plaintext JSON and contains service secrets; keep it only in
   a trusted location.

Normal use needs no USB serial connection, browser tab, Python bridge or companion server. Serial
diagnostics are optional.

## Architecture

```text
HAT microphone ──I2S──> ESP32 firmware
                          ├── ESP-SR WakeNet10: “Alexa”
                          ├── HTTP(S): configured STT (/v1/audio/transcriptions)
                          ├── HTTP(S): OpenClaw channel (/v1/chat/completions, stream:true SSE)
                          └── HTTP(S): configured TTS (/v1/audio/speech, WAV)
HAT speaker <────I2S──────────────┘
```

The firmware orchestrates STT → OpenClaw Chat Completions → TTS over configured service URLs.
OpenClaw is an external service; Yankivo is an HTTP client, **not** a bundled OpenClaw Gateway,
plugin runtime, Protocol A relay or custom backend. This repository does not bundle STT/TTS
models or OpenClaw itself.

Phase 1 is half-duplex with one audio operation at a time. It has no AEC or barge-in. Python tools
under `tools/` are operator-side test/analysis utilities, not part of the deployed system.

## Implementation decisions and limits

- `firmware/` holds the ESP-IDF v5.4.1 product firmware. `audio_dsp.c` now provides the shared
  IN PRODUCTION CAPTURE PATH 36-tap Q15 FIR + 3:1 single-slot converter called by
  `audio_product.c`; legacy ring/VAD helpers remain separately host-tested. Device and host
  measurements are recorded in [docs/capture-dsp-measurements.md](docs/capture-dsp-measurements.md).
- The build is RAM-trimmed for the ESP32-WROOM: Bluetooth, IPv6, WPA3/OWE/Enterprise Wi-Fi and
  mDNS console/browse code are disabled; Wi-Fi/lwIP buffers and task stacks are reduced; the
  setup AP DNS record is IPv4-only. The streaming TTS test path still requires the larger lwIP
  TCP window/send buffers described in [firmware/README.md](firmware/README.md).
- STT transcripts are normalized to one safe UTF-8 line (invalid bytes, controls and invisible
  format characters are dropped; whitespace is collapsed) without rewriting printable content.
  Provider-specific speech guidance, including VoxCPM text conventions, belongs in the saved LLM
  system prompt rather than in firmware text preparation.
- Long TTS input is sent unchanged without speech-provider text rewriting in one OpenAI-compatible
  streaming request (`stream:true`, `stream_format:"sse"`, `response_format:"pcm"`), with no
  fixed character-count limit beyond memory/NVS/HTTP budgets. The device wraps the decoded PCM
  in one streaming WAV header for the existing decoder.
- The Voice HAT decoder accepts PCM16 mono/stereo WAV from 8–96 kHz. 16/24/48 kHz use integer
  repetition; other rates use a Q32 phase accumulator with linear interpolation to 48 kHz. Teardown
  pads the final partial DMA block so the end marker starts on a descriptor boundary.
- `tools/h1_bridge.py` transfers only a bounded 100 ms microphone capture over 1.5 Mbaud UART; it
  is not a continuous raw-I2S transport. `TONE 3` is a bounded low-level 1 kHz speaker test.
- Compile and host-test results are software evidence only. They are not serial, acoustic or
  physical hardware proof.

## Security and physical-access boundary

Physical access to the boards, debugger, flash or reset controls is a **full-compromise boundary**.
NVS/flash contents, including Wi-Fi and provider secrets, are extractable and modifiable; there is
no NVS/flash encryption or secure-element mitigation in Phase 1. **Plaintext-NVS credential
exposure is the sole remaining product follow-up.** Do not provision a device accessible to an
untrusted person.

The local portal is open, unauthenticated HTTP, including after setup. Portal authentication and
CSRF protection are accepted out-of-scope risks, not implemented safeguards. **LAN-only deployment
is a scope assumption, not network access control**: use a trusted isolated LAN and never expose
portal ports or remote administration to the internet.

Startup/retry AP and LAN HTTP can expose exchanged configuration traffic to nearby or local-network
attackers. Factory reset erases device-held settings but does not revoke provider credentials;
rotate/revoke them separately after compromise. Physical GPIO rewiring can also defeat
speaker-control software requests. Logs and evidence must exclude credentials, transcripts and
provider responses; that does not mitigate physical extraction or LAN traffic exposure.

## Repository layout

- `firmware/` — ESP-IDF product source, retained H1 diagnostics and target configuration
- `hardware/` — NodeMCU/Voice HAT V1 pin mapping, ESP32-S3-DevKitC-1 N16R8 target wiring
  (`n16r8` branch, ported/flashed), power choices and BTL constraints
- `hardware/references/` — third-party reference images and provenance/use limits
- `openclaw/` — `/v1/chat/completions` channel contract; OpenClaw is external
- `docs/` — acceptance, requirements, architecture, H1 diagnostics, test plan and traceability
- `tools/` — operator-side diagnostic collection and validation; host tests in `tools/host-test/`
- `assets/brand/` — logo and icon source files

## Start here

- [Final product acceptance](docs/product-acceptance.md)
- [Requirements v1.4](docs/requirements-v1.4.md) and
  [implementation supplement](docs/requirements-v1.4-supplement.md)
- [Deployed architecture](docs/architecture.md) and [openclaw integration](openclaw/README.md)
- [Test plan](docs/test-plan.md), [host-only tests](tools/host-test/README.md) and
  [H1 diagnostic framing](docs/h1-serial-diagnostics.md)
- [Hardware wiring](hardware/README.md) — read before powering the board; use one approved power
  path and never ground the BTL speaker negative terminal.
- [ESP32-S3-DevKitC-1 N16R8 target wiring](hardware/esp32-s3-devkitc-1-n16r8.md) and
  [pinout SVG](hardware/esp32-s3-devkitc-1-n16r8-pinout.svg) — `n16r8` target; firmware ported
  and flashed, physical audio/wake validation open.

## License and contributions

MIT, copyright Macit Giray Gökırmak, 2026. See `LICENSE`. Third-party components, model provenance
and notices are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Contributions must distinguish
architecture from measurements and must not submit credentials, real speech recordings or
unsubstantiated hardware-success claims.
