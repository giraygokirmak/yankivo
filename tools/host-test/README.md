# Host-only Faz 1 tests

These are **HOST-UNIT / synthetic development** tests. They use no microphone,
speaker, COM port, upstream provider, or hardware flash. They are not
SERIAL-HIL, ACOUSTIC, H1/H1b, physical power-cut, or end-to-end acceptance.

There is no checked-in runner script (`run_host_tests.py` is not present in
this repository). Configure the host build from a frozen source tree as shown
below; the tree records and verifies input hashes. The production
`read_response()` function is extracted verbatim for the bounded-reader test;
its function rename is asserted. A missing compiler or runtime is an error,
not a successful test.

## Targets

- `test_audio_dsp.c`: development diagnostics for the earlier DSP/ring path.
  The product capture path in `audio_product.c` takes one channel every third
  48 kHz sample and does not use DSP/FIR/VAD/ring/AEC. Consequently this target
  does not validate Phase 1 audio adequacy or physical microphone alignment.
- `test_portal_config.c`: JSON/config validation and secret-redacting public
  representation, not a live HTTP portal.
- `test_product_protocol.c`: bounded/malformed JSON handling and the accepted
  PCM16 mono/stereo 16/24/48 kHz WAV subset.
- `test_llm_client_bounds.c`: declared and unknown-length HTTP bodies around
  the exact 64-byte limit, incomplete/empty bodies and status rejection. No
  TLS or provider request is made.
- `test_llm_client_transport.c`: compiles the production
  `ykv_stt_test_transcribe()` against a mocked `esp_http_client`. It asserts the
  multipart `Content-Type`/JSON `Accept` header values (the pair that was once
  swapped), the streamed body length from the WAV reader, upstream status
  mapping, audio-read failure handling and an 18,606-character system prompt
  with a 2,048-character user prompt in the mocked LLM request body. No socket,
  TLS session or provider is contacted.
- `test_llm_test_followup.c`: shared 6000 ms beginning-of-speech timing for
  initial and recurring turns, speech-to-silence behavior, bounded follow-up
  pre-roll trimming while waiting for speech, and removal of the former
  follow-up parameter from config/persistence (narrow legacy import only). The extracted
  production VAD/ring trim and checks playback-finish/handoff source ordering. No physical
  capture/playback lifecycle or provider request is executed.
- `test_llm_test_followup_extra.c`: narrow old `followup_ms` stored/backup migration
  (accepted 0..15000 once, wrong-type/duplicate/out-of-range rejected with rollback),
  new-POST rejection, credential/extra/end-silence retention, and serialized-output omission.
- `test_config_store_esp.c`: explicitly mocked NVS sequencing, corruption
  rejection, I/O failure rollback, and opening/clearing, using the shared
  `nvs_mock.c` partition-aware mock. This does not prove physical power-cut
  atomicity and never auto-erases NVS.
- `test_llm_test_store.c` (`llm_test_store_mock`): dedicated `nvs_test`/`testcfg`
  keyed store coverage for `llmtest`/`ttstest`/`stttest`, 18,606-character
  system-prompt round-trip, oversized-record rejection preserving the committed
  record, `erase_all()` failure handling, `appcfg` isolation, BOOT factory-reset
  clear ordering and post-erase reuse; it links the same `nvs_mock.c`.

- `alloc_budget.c` / `alloc_budget.h`: host-only allocation accounting linked with GNU ld
  `--wrap=malloc/--wrap=calloc/--wrap=realloc/--wrap=free` for `test_llm_test_config` and
  `test_llm_test_store`. It enforces a configurable live-byte ceiling (110,592 bytes in the
  long-prompt regressions) to model the board's largest-free-block pressure. The tests cover the
  18,606-character prompt apply/public JSON/stored JSON/LLM+TTS request writers/prompt parsing/NVS
  save+load, malformed/escaped/duplicate/embedded-NUL inputs, Authorization retention and TTS speed
  formatting. Without GNU ld wrapping the accounting helpers are no-ops.

With `llm_test_followup` and `llm_test_followup_extra` the suite has 12 CTest
targets in total. On 2026-12-25 a **host-only, unsanitized** MinGW GCC 16.2.0
run completed **12/12 PASS**. That outcome covers no capture/playback lifecycle,
no physical power cut, and no multi-turn device acceptance. Measured device
multi-turn results are documented separately in `firmware/README.md`; these
host tests do not prove them.
Compile warnings are errors (`-Wall -Wextra -Wpedantic -Werror` on GCC/Clang).
`YKV_HOST_SANITIZERS=ON` requires an instrumented executable that compiles,
links and runs. MinGW availability alone does not establish ASan/UBSan
support. Explicit `YKV_HOST_SANITIZERS=OFF` runs must be labelled
**unsanitized**, and are not sanitizer acceptance.

The frozen-source directory is mandatory. Example:

```sh
cmake -S <frozen-test-tree> -B <host-build-dir> \
  -DYKV_FROZEN_FIRMWARE_DIR=<frozen-firmware-main> \
  -DYKV_HTTP_READER_SOURCE=<extracted-reader.c> \
  -DUNITY_DIR=<idf>/components/unity/unity/src \
  -DCJSON_SOURCE=<idf>/components/json/cJSON/cJSON.c \
  -DCMAKE_C_COMPILER=<host-compiler>
cmake --build <host-build-dir> --verbose
ctest --test-dir <host-build-dir> --output-on-failure
```

KISS FFT 131.2.0 is retained for independent synthetic-spectrum calculations;
its license notices are in `kissfft/`.
