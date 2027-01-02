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

- `test_audio_dsp.c`: host tests for the shared 36-tap Q15 FIR + 3:1 decimator
  now called by the production capture path in `audio_product.c`, plus retained
  ring/VAD helpers. It covers exact DC/startup prefix, zero output, slot 0/1
  discrimination without L+R, 480/481-frame continuity, clipping, invalid
  arguments and independent KISS FFT alias checks. It is still host-only
  synthetic coverage and does not validate physical microphone alignment or
  calibrated speech quality; device measurements are in
  `docs/capture-dsp-measurements.md`.
- `test_portal_config.c`: JSON/config validation and secret-redacting public
  representation, not a live HTTP portal.
- `test_product_protocol.c`: bounded/malformed JSON handling and the accepted
  PCM16 mono/stereo 16/24/48 kHz WAV subset.
- `test_llm_client_bounds.c`: declared and unknown-length HTTP bodies around
  the exact 64-byte limit, incomplete/empty bodies and status rejection. No
  TLS or provider request is made.
- `test_llm_client_transport.c`: compiles the production
  `ykv_stt_test_transcribe()` against a mocked `esp_http_client`. It asserts the
  multipart `Content-Type`/JSON `Accept` header values, the streamed body length
  from the WAV reader, upstream status mapping, audio-read failure handling and a
  long system prompt with a shorter user prompt in the mocked LLM request body.
  No socket, TLS session or provider is contacted.
- `test_llm_test_followup.c`: shared 6000 ms beginning-of-speech timing for
  initial and recurring turns, speech-to-silence behavior, bounded follow-up
  pre-roll trimming while waiting for speech, and removal of the former
  follow-up parameter from config/persistence (narrow legacy import only). The extracted
  production VAD/ring trim and checks playback-finish/handoff source ordering. No physical
  capture/playback lifecycle or provider request is executed.
- `test_llm_test_followup_extra.c`: narrow old `followup_ms` stored/backup migration
  (accepted 0..15000 once, wrong-type/duplicate/out-of-range rejected with rollback),
  new-POST rejection, credential/extra/end-silence retention, and serialized-output omission.
- `test_status_led_pattern.c`: pure status-LED state/colour selection. Covers the 2027-01-02
  vocabulary: idle is always off (no Wi-Fi ready blue), listening is solid green, active turn
  processing is the rainbow pulse independent of `ykv_thinking_active()`, and error red has
  highest priority.
- `test_config_store_esp.c`: explicitly mocked NVS sequencing, corruption
  rejection, I/O failure rollback, and opening/clearing, using the shared
  `nvs_mock.c` partition-aware mock. This does not prove physical power-cut
  atomicity and never auto-erases NVS.
- `test_llm_test_store.c` (`llm_test_store_mock`): shared `nvs`/`testcfg`
  keyed store coverage for `llmtest`/`ttstest`/`stttest`, long system-prompt
  round-trip, oversized-record rejection preserving the committed record,
  `erase_all()` failure handling, `appcfg` isolation, BOOT factory-reset clear
  ordering and post-erase reuse; it links the same `nvs_mock.c`.

- `alloc_budget.c` / `alloc_budget.h`: host-only allocation accounting linked with GNU ld
  `--wrap=malloc/--wrap=calloc/--wrap=realloc/--wrap=free` for `test_llm_test_config` and
  `test_llm_test_store`. It enforces a configurable live-byte ceiling (110,592 bytes in the
  long-prompt regressions) to model the board's largest-free-block pressure. The tests cover
  long-prompt apply/public JSON/stored JSON/LLM+TTS request writers/prompt parsing/NVS save+load,
  malformed/escaped/duplicate/embedded-NUL inputs, Authorization retention and TTS speed
  formatting. Without GNU ld wrapping the accounting helpers are no-ops.

With `llm_test_followup` and `llm_test_followup_extra` the suite has 11 CTest targets in total.
Host tests cover software/config behavior only: they do not prove capture/playback lifecycle,
physical power-cut safety, or multi-turn device acceptance. Measured device behavior is documented
separately in `firmware/README.md`; host tests do not prove it.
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
