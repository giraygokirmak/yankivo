# Firmware

This directory contains a bounded **H1 diagnostic** image for ESP32-WROOM / NodeMCU-32S,
plus product modules that are not yet a device-verified runtime. It uses the pinned ESP-IDF
v5.4.1 toolchain and the pin definitions in [hardware/README.md](../hardware/README.md).
The diagnostic commands remain passive `STATUS`, 100 ms stop-capture-then-transfer USB
diagnostic capture, and bounded `TONE 3` / `TONEOFF 3` operations. One audio operation at a
time is allowed; captured PCM is never physical proof.

The product-side sources (`app_config.c`, `config_store*.c`, `portal_server.c`, `wifi_mgmt.c`,
`turn.c`, `wake.c`, `llm_client.c`, `audio_product.c`, `audio_dsp.c`, `json_protocol.c`,
`wav.c`) compile and are exercised by host-only tests where available. They have not been
validated on device; TLS, live portal provisioning, real turn orchestration, wake-word
detection and real upstream integrations remain **not verified / blocked**.

Current results and full artifact hashes are in the
[H1 evidence summary](../docs/h1-evidence-summary.md). New authorized image
`D1B03A99566579A97641D41FC9B20F219CEBEAE21456BEA55022644306CBCBCD` passes the unchanged
explicit-write software counter gate in both its enabled/disabled 3 s operations. It has 29
qualifying contiguous 100 ms host windows in enabled and zero disabled; it does not close H1.
The former image `AEB08F61...4A7` retains its historic failure, and its 16 RAW transport records
are not reassigned. H0 has partial operator identity observations. On 2026-11-26 wrong-pinout-based
previous wiring was disclosed and the seven corrected routes were operator-traced. Operator later
reported no external 5 V, unpowered continuity cross-check and VIN-to-pin-2 only; numeric
measurements and adapter label remain absent. LED identity/polarity remain **NOT VERIFIED**.
No GPIO is guessed or treated as physical/acoustic proof.
The required boot/AP/STA/idle/capture/process/play/error LED patterns are not documented as
implemented and no direct LED observation is claimed.

Network credentials and secrets must not be written into source files or Git history.
