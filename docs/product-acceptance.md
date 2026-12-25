# Yankivo physical product acceptance

## Final disposition

**ACCEPTED — working end-to-end product. Physical end-user acceptance recorded on 2026-12-25.**
The deployed firmware source baseline is `da5d51d`. The end user explicitly reports successful
physical testing and accepts the product for real-world use.

This is the current product-status authority. Earlier `BLOCKED`, `NOT EXECUTED`, `NOT MEASURED`,
`incomplete`, missing-runtime and missing-credential statements describe the dated increment in
which they were written. They are preserved as development records, not a current backlog or a
claim that the accepted device does not work.

| Acceptance field | Record |
| --- | --- |
| Tester | End user / operator |
| Acceptance date | 2026-12-25 |
| Method | Physical device, spoken wake/request and audible response; no simulated flow |
| Disposition | Successful physical end-to-end test; accepted for real-world use |
| Evidence basis | Explicit tester declaration, plus the previously preserved device logs and operator listening observations |
| Firmware source baseline | `da5d51d` (documentation-only follow-up commit does not change this firmware) |
| Secret handling | No real endpoint, credential, provider identity or backup JSON is copied into this record |

## Accepted physical flow

```text
“Hi, Jason” (ESP-SR WakeNet9s)
  -> accepted-wake acknowledgement chime
  -> Voice HAT microphone capture
  -> configured STT transcription
  -> OpenClaw /v1/chat/completions
  -> configured TTS synthesis
  -> Voice HAT speaker playback
  -> idle / listening again
```

The user confirms that the device hears the physical wake phrase, starts listening, sends the
speech through STT and completes the entire spoken-response flow. No serial console, open portal
page, Python bridge, Yankivo backend or custom companion service is needed for a normal turn.

## Completed acceptance items

| Scope | Current disposition | Basis |
| --- | --- | --- |
| Full product STT -> turn -> real LLM -> TTS chain | **COMPLETE / ACCEPTED** | End-user physical end-to-end testing and explicit declaration that no work remains in this item. |
| OpenClaw channel integration | **COMPLETE / ACCEPTED** | Successful operation through OpenClaw's `/v1/chat/completions` HTTP API. |
| Physical wake-word detection and acoustic listening | **COMPLETE / ACCEPTED** | WakeNet9s `wn9s_hijason`, phrase “Hi, Jason”, followed by capture and upstream delivery on the device. |
| Product runtime, credential/configuration storage and persistence | **COMPLETE / ACCEPTED** | End-to-end product integration and end-user confirmation of the active stores. |
| Configuration/test-record backup and restore | **COMPLETE / ACCEPTED** | End-user confirmation of the working tested mechanism. |
| Overall physical product use | **ACCEPTED** | The end user found the real-world end-to-end product successful. |

The generic LLM client is the deployed OpenClaw channel: it posts configured model/messages and
`stream:false` to the configured `/v1/chat/completions` endpoint. The saved test-record JSON
extras can include OpenClaw's optional top-level `user` field. OpenClaw is an external dependency;
Yankivo does not bundle its Gateway, implement a plugin runtime or add an intermediary service.
The former `oc.*` Gateway-agent contract remains retired and is not being revived under a new name.
Current acceptance of the working HTTP integration does not depend on that obsolete contract.

Two implemented entry paths share the same upstream/audio building blocks:

- Wake-net and the STT panel use saved `stttest`/`llmtest`/`ttstest` records and the shared capture,
  wake-cue, STT, LLM, streamed-TTS and playback orchestration.
- The complete schema-4 `appcfg` runtime supports the product `turn.c` path and its development
  `POST /api/turn` trigger. Product configuration and test-panel records remain distinct stores.
  The operator confirms that product integration, persistence and end-to-end testing are complete.

The acknowledgement cue plays only for an accepted wake start, before recording. Panel starts,
rejected/busy starts and manual playback do not emit it. Wake/capture stay excluded while a turn,
playback, configuration or backup/restore operation owns the shared resources.

## Requirements and evidence reconciliation

The open `microWakeWord` selection and the blanket “no OpenClaw integration” baseline statements
were superseded by operator decision: the implemented selection is ESP-SR WakeNet9s `wn9s_hijason`
and the selected LLM upstream is OpenClaw Chat Completions. The device's ability to call an ordinary
OpenAI-compatible `/v1` client endpoint is preserved. Retired `YKV-OC-*` requirements are historical
identifiers, not aliases or fabricated passes for the new integration.

No historical negative result is rewritten into a pass. Old reports still describe exactly the
hardware, image and conditions they originally measured. The new acceptance is a separate,
explicitly attributed operator/end-user record. This declaration supplies no invented WER, FAR/FRR,
latency, duration, acoustic or electrical numbers; fields without supplied measurements are not
assigned values merely to produce a more impressive report. Those evidentiary details are not
outstanding product-implementation work and do not reverse this acceptance.

## Component provenance

The locked wake model is ESP-SR 2.6.2 `wn9s_hijason`; its source and upstream notice are retained
in [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md). This record does not claim third-party
ownership or endorsement by a wake-word brand owner.

## Shared 6000 ms follow-up physical regression

A later controlled physical regression on 2026-12-25 validated the shared 6000 ms
no-speech follow-up behavior and a 12-turn automatic continuation on the flashed image
`E6FFC214C18B86CDCD043E81F8D0DD2047564E2C09F96E76554D35CC283C265E`. All 12 answers were
lossless, no capture ended early, and the following silent window closed locally at 6000 ms
without an STT request. Full measurements, the host suite result and the rejected-iteration
record are in [the shared 6000 ms report](shared-followup-6000ms-report.md). That report is a
separate regression record; it does not alter the end-user acceptance, the plaintext-NVS risk
boundary or the fact that its first turn was API-triggered rather than wake-word-triggered.

## One tracked follow-up

**Credentials in NVS remain unencrypted plaintext.** Wi-Fi and service credentials recoverable by
physical flash/NVS extraction are the sole open product-risk follow-up named by the operator.
Encryption is not silently claimed by this acceptance.

The plaintext backup/restore format likewise must be kept in a trusted location. The local portal
is intentionally unauthenticated HTTP on a trusted LAN; this is an accepted scope/risk boundary,
not a newly discovered unfinished feature. No other open product task is recorded by the 2026-12-25
end-user acceptance.

## Evidence boundary for this documentation revision

This revision records and reconciles the end user's declaration and existing repository/device
records. It did not rerun the physical tests, flash the device, change firmware, expose credentials
or generate replacement numeric measurements. Committing this record is not represented as a new
device test. The separate 12-turn follow-up regression linked above was run on the shared-6000 ms
image and is recorded in its own report; it is not a new end-user acceptance.
