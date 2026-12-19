# Yankivo

<div align="center">
  <img src="assets/brand/yankivo-logo.svg" alt="Yankivo" width="760">

  **An ESP32-WROOM voice interface for OpenClaw**

  Listen. Think. Echo.
</div>

> **Status:** Phase 1 H1 is **FAIL/open**. The bounded H1 diagnostic firmware builds and flashes;
> ten-block raw serial capture integrity passes; the new image passes the explicit-write software
> counter gate and bounded tone comparison, while H1 remains open. No intelligible
> device-microphone result has been established. H0 is **closed** by operator confirmation on
> 2026-12-16. For H1 development the operator working convention **slot 0 = right microphone,
> slot 1 = left microphone** is accepted without a further mapping trial. DSP, wake-word and
> end-to-end turn testing remain unverified or blocked. The 192 KiB boot capture arena still does
> not fit, so the STT panel streams Voice HAT slot 0 to the provider while it records (chunked
> multipart, no capture buffer bound), ends on ~1 s of silence or on the page button, and the
> configured real endpoint accepts the stream; that is a command-level device capture, not an
> accepted acoustic result. No product STT/turn/TTS loop has been executed. The STT panel's
> silence end is now the configured `silence_ms` (default 600 ms, 300-2000 ms, stored in NVS).
> See the [current H1 evidence summary](docs/h1-evidence-summary.md).

The target is one offline-configured ESP32-WROOM/NodeMCU-32S with a Google AIY Voice HAT V1.
The name combines the Turkish word "yankı" (echo) with the idea of voice.

## Target product architecture

```text
HAT microphone ──I2S──> ESP32 firmware
                          ├── HTTPS: existing STT service (/v1)
                          ├── HTTPS: existing OpenClaw Gateway (/v1/chat/completions, non-streaming)
                          └── HTTPS: existing TTS service (/v1)
HAT speaker <────I2S──────────────┘
```

The firmware orchestrates STT → OpenClaw → TTS directly. The product has **no Python backend,
bridge, database, intermediate relay, or custom companion service**. OpenAI-SDK-compatible field
contracts are selected in device NVS; real provider/model/voice/agent identifiers and credentials
must not be baked into source or published in reports.

This repository does not bundle STT/TTS models or OpenClaw itself. Those are existing services.
Phase 1 isolates microphone and speaker paths first, has no AEC/barge-in, and runs half-duplex on
one tested route and command. A Python host tool is only an operator-side test/analysis utility,
not part of the deployed system.

## Current diagnostic scope

- `firmware/` contains an ESP-IDF v5.4.1 H1 diagnostic source plus host-tested product modules
  (configuration store, setup portal, Wi-Fi management, turn control, wake and upstream client
  scaffolding). These modules compile and pass host unit tests only; they have not been validated
  on device and are not yet a verified product runtime.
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
there is no NVS/flash encryption or secure-element mitigation in Phase 1. Do not provision a device
that an untrusted person can access.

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

- `firmware/` — H1 ESP-IDF source and target board configuration
- `hardware/` — NodeMCU/Voice HAT V1 pin mapping, power choices, and BTL constraints
- `hardware/references/` — operator-supplied generic pinout illustrations, checksums and use limits
- `openclaw/` — integration notes, not a local backend
- `docs/` — requirements v1.4, architecture, protocol, H1 diagnostics, test plan, and traceability
- `tools/` — operator-side diagnostic collection and validation only
- `assets/brand/` — logo and icon source files

## Start here

Read [requirements v1.4](docs/requirements-v1.4.md) as the implementation baseline and
[test plan](docs/test-plan.md) for gate/evidence definitions. Read
[hardware wiring](hardware/README.md) before powering the board: use only one approved power path
and never ground the BTL speaker negative terminal. [H1 diagnostic framing](docs/h1-serial-diagnostics.md)
describes the actual bounded records and their counter limitations. No product provisioning or
upstream run is available yet.

## License and contributions

MIT, copyright Macit Giray Gökırmak, 2026. See `LICENSE`. Contributions must distinguish target
architecture from executed measurements and must not submit credentials, real speech recordings, or
unverified hardware-success claims.

## Device-side STT -> LLM -> TTS -> Voice HAT chain (2026-12-18)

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
- Limits: audio was not listened to (ACOUSTIC **NOT EXECUTED**), and no real spoken end-to-end
  turn with the real LLM was executed (**NOT EXECUTED**). The chain uses the saved test settings
  (`llmtest`/`ttstest`), not the incomplete product `appcfg`.

- **System prompt on every LLM request (2026-12-18).** The LLM test panel keeps its
  `İstek metni` box as the user message and also has a `Sistem istemi (system rolü; boşsa
  gönderilmez)` textarea (`#llm-system`, no `maxlength`). The value is stored in the `llmtest`
  NVS record under `system_prompt`, returned by `GET /api/llm-test/config` (it is not a secret)
  and validated as strict UTF-8 with only TAB/LF/CR as C0 controls (DEL rejected). There is no
  fixed character cap: persistence is bounded only by the `llmtest` JSON/NVS budget (3 NVS pages
  = 12 KiB) and prompt request bodies by the 16 KiB HTTP/body budget plus available heap. When
  non-empty it is sent as the leading `{"role":"system","content":...}` message in every LLM
  request: the panel request, the device STT->LLM->TTS pipeline (user content stays the unchanged
  STT transcript) and the product `turn.c` path (`ykv_direct_chat`); an empty value sends no
  system message. Host `ctest` 9/9 PASS (system prompt apply/round-trip/encode/public/reject,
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
  `llmtest`/`ttstest`/`stttest` record fits the 12 KiB NVS JSON budget, prompt/config POST bodies
  are limited to 16 KiB by the HTTP/heap budget, responses by `YKV_HTTP_RESPONSE_MAX` (16 KiB),
  STT/TTS requests are sized dynamically from the heap, and TTS input is spoken in
  sentence/word-boundary ~180-scalar provider pieces with no piece-count cap. `appcfg` is schema 4;
  older/unknown schemas never load, are never migrated and their secrets are never reused. An
  authorized first-setup provisioning save replaces an incompatible-schema `appcfg` namespace
  with a fresh schema-4 generation 1 so an upgraded device can still join Wi-Fi; corrupt
  current-schema records still fail closed rather than being overwritten.

- **Service settings inside their test panels, schema-4 provisioning and device verification (2026-12-19).**
  The rejected `475418e` shared `#services` layout and the later standalone `.service-settings`
  fieldsets are gone. STT configuration fields (`surl`/`smodel`/`sauth`/`sconfigured`/`slang`/
  `stimeout`/`smax`) live permanently inside `#stt-test`, LLM fields (`lurl`/`lmodel`/`lauth`/
  `lconfigured`/`ltimeout`) inside `#llm-test`, and TTS fields (`turl`/`tmodel`/`tauth`/
  `tconfigured`/`voice`/`ttimeout`/`speed`) inside `#tts-test`; there is no combined
  `Hizmet ayarları (STT, LLM, TTS)` heading/container and no duplicated field. The fields keep
  `form="settings"` association so they still submit with `#save`, while the three test panels
  start `hidden disabled` in raw markup; `setServices()` toggles all three panels and `load()`
  enables them when `wifi_ready&&connected` so a staged Wi-Fi-only record (`complete:false`) can
  be completed after STA verification. Only the single bottom `#stt-test` panel carries
  `stt-language`/`stt-timeout`/`stt-silence`. The 2026-12-19 dedupe commit (`014097b`) removed
  the duplicate test-only `llm-url`/`llm-model`, `tts-url`/`tts-model`, `stt-url`/`stt-model`
  controls and the `Temel URL (/v1 ile bitmeli)` label: each panel now has exactly one
  settings-backed `Temel URL` control (`lurl`/`turl`/`surl`) and one `Model` control
  (`lmodel`/`tmodel`/`smodel`), loaders only fill them when empty, and clearing a test config
  empties its retained URL/model fields. Host regression assertions in
  `tools/host-test/test_provisioning.c` enforce per-test-panel field ownership, unique service
  fields, no duplicate URL/model labels or controls, no shared/combined container,
  `form="settings"` association, raw hidden/disabled markup, `#save` before the single bottom
  `#stt-test`, and `wifi_ready&&connected` activation.
  `portal.html` is strict UTF-8 (47,111 bytes, sha256 `9d3c8c60883d56dc619ecbe8c3097b6e1f3232b1bf45e28f397adfb80fc948c6`,
  zero `maxlength`); the embedded gzip asset is 12,238 bytes (sha256
  `0fba64627f4fc91bc14e3d7fce778374dc3bc5980c5d97112908ccf36904c98c`) and serves byte-equal.
  Host `ctest` 9/9 PASS (HOST-UNIT, unsanitized MinGW GCC 16.2.0 build; MinGW reported
  `YKV_SANITIZER_RUNTIME_WORKS - Failed`, so no ASan/UBSan claim). Firmware rebuilt to `yankivo.bin`
  `0xfb6b0` (1,029,808 bytes, 44% app slot free), firmware `014097b`, and flashed to COM7.
  Earlier SERIAL-HIL first-setup boot (image `0xfb6e0`, after the authorized save to `corpse`; host
  stayed on `bride`, never joined `yankivo-setup`) logged `Verified Wi-Fi configuration generation
  1; STA-only boot`, `Free heap: 168384; largest: 110592; config generation: 1`, `STA ready:
  192.168.2.117; portal http://192.168.2.117`, `Portal mDNS: http://yankivo.local`. Current
  `014097b` post-flash boot answered over LAN. NETWORK-HIL partial: `GET /api/diagnostics` returned
  200 (`firmware_version:"014097b"`, `generation:1`, `sta_connected:true`, `ap_active:false`,
  `join_state:"connected"`, `last_error:""`, `portal_asset_bytes:12238`, RSSI -68 dBm);
  `GET /api/config` returned 200 (`schema:4`, `wifi.ssid:"corpse"`, `password_configured:true`,
  `wifi_ready:true`, `complete:false`, no secrets, ten missing STT/LLM/TTS fields). Headless Chrome
  against the real device showed the status `Wi‑Fi bağlı. Şimdi STT, LLM ve TTS ayarlarını tamamlayın.`,
  `#save` before the single bottom `#stt-test`, no `id="services"`/`.service-settings` and no
  combined `Hizmet ayarları (STT, LLM, TTS)` heading, each service's fields inside its own test
  panel and unique, exactly one `Temel URL` label and one `Model` label per panel (3 total each),
  no old duplicate labels/controls, and zero `maxlength`. Limits: autonomous `appcfg` remains staged Wi-Fi-only
  (`complete:false`, service endpoints empty); full-service save, captive OS prompts, BOOT30, mDNS
  collision and power-loss wrap are NOT MEASURED; no pipeline was re-recorded on this image;
  ACOUSTIC remains **NOT EXECUTED**.

- **HTTP 409 from the real LLM (2026-12-18).** The `user` extra (`yankivo/esp32/main`)
  maps every device request to one OpenClaw session, `agent:main:openai-user:yankivo/esp32/main`.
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
  the operator and the 40% level were not listened to by the agent (ACOUSTIC **NOT EXECUTED**);
  the operator's listening check is outstanding.
