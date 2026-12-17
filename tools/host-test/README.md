# Host-only Faz 1 tests

These are **HOST-UNIT / synthetic development** tests. They use no microphone,
speaker, COM port, upstream provider, or hardware flash. They are not
SERIAL-HIL, ACOUSTIC, H1/H1b, physical power-cut, or end-to-end acceptance.

The recommended Windows runner is `Z:\yankivo-work\run_host_tests.py`. It
copies the firmware and test inputs to a frozen `Z:` tree, records SHA-256 for
every copied input, and checks that both the originals and copies still match
before and after configuration, compilation, and CTest. The production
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
  mapping and audio-read failure handling. No socket, TLS session or provider
  is contacted.
- `test_config_store_esp.c`: explicitly mocked NVS sequencing, corruption
  rejection, I/O failure rollback, and opening/clearing. This does not prove
  physical power-cut atomicity and never auto-erases NVS.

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
