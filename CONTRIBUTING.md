# Contributing to Yankivo

Thank you for your interest! Yankivo is a working, physically accepted ESP32-WROOM voice product
using a Google AIY Voice HAT V1, ESP-SR WakeNet9s “Hi, Jason” wake detection, configured STT/TTS
services and OpenClaw `/v1/chat/completions`. The current product status and acceptance scope are
in [docs/product-acceptance.md](docs/product-acceptance.md).

## How to contribute

- Open an issue to propose firmware behavior, audio processing, hardware support or documentation
  improvements.
- Preserve the working end-to-end wake, capture, STT, OpenClaw, TTS and Voice HAT playback flow.
- Improve configuration safety and diagnostics without exposing credentials or speech content.
- The tracked NVS plaintext-credential follow-up is the sole open product-risk item named by the
  end-user acceptance; do not claim encryption until it is implemented and tested.
- Distinguish current implementation, historical diagnostic evidence and newly proposed work.

## Workflow

1. Open or comment on an issue describing what you plan to change.
2. Create a focused branch and make your changes.
3. For firmware work, describe the board, toolchain version and hardware dependencies in the
   pull-request description.
4. Run relevant host tests/builds and clearly report their limits. Physical or provider claims need
   their actual device/provider evidence or an explicitly attributed operator acceptance.
5. Submit the pull request and reference the issue. Never flash or change a device partition layout
   without the required authorization; preserve NVS and unrelated partitions.

## Style

- All documentation, README content and code comments must be written in English.
- Follow the conventions already used in the repository.
- Keep changes focused and avoid mixing unrelated cleanup with functional work.

## Reporting security issues

Please do not include real credentials, tokens, provider URLs, personal data or unredacted backup
JSON in issue reports. Mark any security-sensitive finding clearly so it can be handled responsibly.
