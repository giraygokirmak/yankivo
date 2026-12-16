# Yankivo target architecture

The implementation baseline is [requirements v1.4](requirements-v1.4.md). This is a target design,
not evidence that any production path or upstream connectivity has executed. The older v1.3 Python
server, connector, Protocol A and intermediate architecture are **superseded**.

## Phase 1 topology

```text
Google AIY Voice HAT V1 microphone
                │ I2S (Philips, 48 kHz, stereo 32-bit slots)
                ▼
ESP32-WROOM / NodeMCU-32S firmware
                │ local DSP: select slot, normalize, decimate to 16 kHz mono s16le
                │ half duplex without AEC or barge-in
                ├── STT: HTTPS /v1-compatible transcription request
                │           │ WAV, multipart streamed using an explicit Content-Length
                │           ▼
                │       transcribed text
                │           │
                │           ▼
                │ OpenClaw Gateway: HTTPS /v1/chat/completions, non-streaming
                │           │ response text
                │           ▼
                │ TTS: HTTPS /v1-compatible WAV synthesis
                │           │ bounded parse, PCM channel/sample conversion
                └───────────┘
                            ▼ I2S to MAX98357A, then BTL speaker
```

The three HTTP clients live in the firmware. Existing OpenClaw Gateway, STT and TTS services are
external dependencies, not repository backends. Yankivo adds no database, companion daemon, cloud
proxy, Python service, gateway adapter or Protocol A. Sequentially used TLS connections are the WROOM
memory baseline; no independent persistent acoustic full-duplex operation is promised in Phase 1.

## Device configuration and local networking

Connection settings, SSID/password, endpoints, provider/model/voice/agent selections and provider
secrets belong in NVS, with supported bounds and redacted logging. Values are not publication inputs
in source. An open provisioning/retry AP exists initially, after any unsuccessful configuration
attempt (including a post-setup write while retaining the previous valid config), and after BOOT30
factory reset, not after a temporary runtime Wi-Fi loss. Normal operation uses STA, mDNS and a plain-HTTP
settings portal. Accepted Phase 1 local-portal auth/CSRF and physical flash-read limitations do not
permit secret exposure in logs or reports. Real upstreams require certificate-validated HTTPS.

## Audio and control

The diagnostic baseline is 48 kHz stereo 32-bit Philips/MSB slots. Real records must establish
microphone mapping, sample encoding and filter performance before calibration. STT compression or
proprietary codecs are out of Phase 1; a TTS stream uses explicitly bounded WAV/Pcm interpretation.
Audio does not bypass the agent through a custom Yankivo service. Wake-word uses a ready ESP32-
compatible microWakeWord model; no custom Turkish model is assumed.

Every request, timeout, cancellation and recovery operation must preserve amplifier safety and
finite storage. MAX98357A enable stays requested low during boot, faults, reconfiguration, and
unpowered reset. Only one approved 5 V/USB source is used, and `SPKR_L-` must never be grounded.

## H1 vs. product

`firmware/` and `tools/h1_bridge.py` currently concern **bounded diagnostic exploration only**. Their
`YKH+0x01` USB records are not a product network protocol, streaming service or an electrical or
acoustic gate. A host self-test may verify parser rules only. Actual firmware execution is reported
`SERIAL-HIL`, real host-speaker/microphone interaction `ACOUSTIC`, and an actual configured provider
call `REAL-UPSTREAM`. None of these categories is interchangeable.

See [H1 diagnostic framing](h1-serial-diagnostics.md) and [test plan](test-plan.md) for measurable
gate definitions. OpenClaw environment documentation remains a note source; no middleware needs to
be installed to implement the direct /v1 client.
