# OpenClaw integration

## Status

**Implemented and accepted on the physical device (2026-12-25).** Yankivo uses OpenClaw as its
configured LLM upstream through the OpenAI-compatible `POST /v1/chat/completions` HTTP endpoint.
The end user has exercised the channel in the complete STT -> OpenClaw -> TTS response flow.

The implementation lives in the ESP32 firmware, principally `firmware/main/llm_client.c` and
`firmware/main/json_protocol.c`, with settings persisted through the credential/configuration
stores. There is no OpenClaw server, plugin runtime, Python bridge, adapter service or planned
connector waiting to be written in this directory.

## Device-side contract

- The configured LLM base URL identifies the external OpenClaw service; the client requests its
  `/chat/completions` suffix, using the saved model and `Authorization` configuration.
- Requests use non-streaming JSON, `stream:false`, an optional saved system message and the current
  user text. Saved test-record `extras` support OpenClaw's top-level `user` field.
- Responses are bounded and validated before answer text reaches TTS. HTTP/authentication/TLS
  errors use the device error path; validation is not disabled for HTTPS endpoints.
- OpenClaw session behavior is external to the device. Yankivo does not persist transcripts or
  answers as conversation history and does not add a Yankivo session protocol.
- The current HTTP client is not the retired schema-4 `oc.*` Gateway-agent/session-header contract.
  Those historical requirement IDs and their planned test labels are not claimed as evidence.

## Operations

Enter the OpenClaw service URL, model and authorization value through the device portal, together
with STT/TTS settings. For the wake/shared test-record chain, saved JSON extras may carry the
optional `user` value required by an OpenClaw session. Do not commit real endpoints, identities,
`Authorization` values, backup files or other credentials.

See [deployed architecture](../docs/architecture.md) and
[physical product acceptance](../docs/product-acceptance.md) for the current status.
