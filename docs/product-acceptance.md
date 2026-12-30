# Yankivo physical product acceptance

## Final disposition

**ACCEPTED — working end-to-end product.** The end user physically tested and accepted the product
for real-world use. The deployed firmware source baseline is `da5d51d`.

This is the current product-status authority. Earlier `BLOCKED`, `NOT EXECUTED`, `NOT MEASURED`,
`incomplete`, missing-runtime and missing-credential statements describe the dated increment in
which they were written; they are preserved as development records, not a current backlog or a
claim that the accepted device does not work.

| Acceptance field | Record |
| --- | --- |
| Tester | End user / operator |
| Method | Physical device, spoken wake/request and audible response |
| Disposition | Successful physical end-to-end test; accepted for real-world use |
| Firmware source baseline | `da5d51d` |
| Secret handling | No real endpoint, credential, provider identity or backup JSON is recorded here |

## Accepted physical flow

```text
“Alexa” (ESP-SR WakeNet10 `wn10_alexa`; historical acceptance was WakeNet9s “Hi, Jason”)
  -> accepted-wake acknowledgement chime
  -> Voice HAT microphone capture
  -> configured STT transcription
  -> OpenClaw /v1/chat/completions
  -> configured TTS synthesis
  -> Voice HAT speaker playback
  -> idle / listening again
```

The device hears the physical wake phrase, starts listening, sends the speech through STT and
completes the spoken-response flow. No serial console, open portal page, Python bridge, Yankivo
backend or companion service is needed for a normal turn.

## Accepted scope

| Scope | Disposition | Basis |
| --- | --- | --- |
| Full product STT -> turn -> LLM -> TTS chain | **ACCEPTED** | End-user physical end-to-end testing. |
| OpenClaw channel integration | **ACCEPTED** | Operation through OpenClaw `/v1/chat/completions`. |
| Physical wake-word detection and acoustic listening | **ACCEPTED (historical WakeNet9s; current WakeNet10 verified 2026-12-30)** | Historical acceptance on WakeNet9s `wn9s_hijason` phrase “Hi, Jason” followed by capture/upstream delivery. The current WakeNet10 `wn10_alexa` “Alexa” build validates and creates its embedded model and passed a live acoustic “Alexa” wake -> wake-tone -> STT -> LLM -> TTS -> playback turn on 2026-12-30 (see traceability increment). |
| Product runtime, credential/configuration storage and persistence | **ACCEPTED** | End-to-end integration and confirmation of the active stores. |
| Configuration/test-record backup and restore | **ACCEPTED** | Confirmation of the working tested mechanism. |
| Overall physical product use | **ACCEPTED** | End-user real-world use confirmation. |

The LLM client is the deployed OpenClaw channel: it posts configured model/messages and
`stream:false` to the configured `/v1/chat/completions` endpoint. Saved test-record JSON extras
may include OpenClaw's optional top-level `user` field. OpenClaw is an external dependency;
Yankivo does not bundle its Gateway, implement a plugin runtime or add an intermediary service.
The former `oc.*` Gateway-agent contract and retired `YKV-OC-*` requirements remain historical and
are not revived under new names.

Two implemented entry paths share the same upstream/audio building blocks:

- Wake-net and the STT panel use saved `stttest`/`llmtest`/`ttstest` records and the shared capture,
  wake cue, STT, LLM, streamed-TTS and playback orchestration.
- The complete schema-4 `appcfg` runtime supports the product `turn.c` path and its development
  `POST /api/turn` trigger. Product configuration and test-panel records remain distinct stores.

The acknowledgement cue plays only for an accepted wake start, before recording. Panel starts,
rejected/busy starts and manual playback do not emit it. Wake/capture stay excluded while a turn,
playback, configuration or backup/restore operation owns the shared resources.

## Shared 6000 ms follow-up behavior

Initial and automatic follow-up turns share one 6000 ms no-speech rule, inclusive of microphone
warm-up. A follow-up opens only after successful physical playback teardown; speech during the
window continues the same chain without another wake/chime, while no speech closes locally
without an STT request. The former separate `followup_ms` setting is removed; one narrow legacy
stored-import tolerance preserves existing settings. The firmware contract and limits are in
[firmware/README.md](../firmware/README.md). This behavior is part of the implementation contract,
not a separate new end-user acceptance.

## Requirements and evidence reconciliation

The former `microWakeWord` selection and blanket “no OpenClaw integration” baseline statements
were superseded by operator decision: the implemented wake engine was ESP-SR WakeNet9s
`wn9s_hijason` and is now selected as ESP-SR WakeNet10 `wn10_alexa` (“Alexa”); the selected LLM upstream is OpenClaw Chat Completions. The device's ability to
call an ordinary OpenAI-compatible `/v1` client endpoint is preserved.

No historical negative result is rewritten into a pass. The acceptance is attributed to the end
user; no unmeasured WER, FAR/FRR, latency, duration, acoustic or electrical number is invented.
Missing measurements are not an outstanding implementation backlog and do not reverse acceptance.

## Component provenance

The current selected wake model is ESP-SR 2.6.2 `wn10_alexa` (historical: `wn9s_hijason`); source and upstream notice are in
[THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md). This record does not claim third-party
ownership or endorsement by a wake-word brand owner.

## Tracked product-risk follow-up

**Credentials in NVS remain unencrypted plaintext.** Wi-Fi and service credentials recoverable by
physical flash/NVS extraction are the sole open product-risk follow-up. Encryption is not
implemented or claimed. The plaintext backup/restore format must be kept in a trusted location.

The local portal is intentionally open HTTP on a trusted LAN; this is an accepted scope/risk
boundary, not an unfinished feature. No other open product task is recorded by the acceptance.
