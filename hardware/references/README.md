# Pinout reference provenance and limitations

**Third-party material:** the two image files are operator-supplied third-party illustrations,
not work covered by the repository's root MIT licence. Original source must be verified before
public/external distribution; no copyright or licence ownership is transferred by this inclusion.
The Raspberry Pi image's author/source URL and licence have not been established. Last Minute
Engineers' source page gives the provenance for the second image but no redistribution licence.

These references are documentation aids, **not acceptance evidence** and not substitutes for a
board-specific schematic or unpowered inspection of the actual assembly. Physical wiring errors
were reported by the operator on 2026-11-26; the earlier general `APPARENTLY CORRECT` visual review
is superseded by that report and must not be used as evidence that a route was correct.

## Reference 1 — Raspberry Pi 40-pin physical numbering

The operator supplied a Raspberry Pi 3 Model B+ 40-pin header image in the conversation on
2026-11-26. The unchanged operator-provided file is preserved here:

- [Raspberry Pi 40-pin physical-numbering reference](raspberry-pi-40pin-physical-numbering.png)
- Original filename: `Raspberry-Pi-GPIO-Header-with-Photo.png`
- PNG, 1500 × 1000 pixels, 1,392,240 bytes
- SHA-256: `2B31F631950DBA50C9E9096BF96B2C93803E107C51B2623B0AE7CBFC5765B8DD`
- Original-image source URL and licence/redistribution permission: **NOT ESTABLISHED**

![Raspberry Pi 40-pin physical-numbering reference](raspberry-pi-40pin-physical-numbering.png)

This reference may be used only to explain the **standard physical 40-pin numbering convention**.
The square pad identifies pin 1; pin 17 is the other 3V3 position shown in the illustration. Verify
that orientation on the actual connector rather than relying on this text description. Pin 1 is 3V3,
pins 2/4 are 5 V and pin 6 is Ground in that numbering scheme. The image does **not** show the
actual Yankivo wiring, the AIY Voice HAT revision, signalled routes, voltage or wire function.
The Raspberry Pi GPIO designations printed in the coloured bands are **not** ESP32 GPIO assignments.

For official Raspberry Pi GPIO documentation, see:
<https://www.raspberrypi.com/documentation/computers/raspberry-pi.html#gpio-and-the-40-pin-header>
This URL is the general source reference for the project, not a proven original-image attribution
or licence claim.

## Reference 2 — ESP32 devkit v1 pinout

The operator supplied an image bearing the marks **ESP32 Dev. Board Pinout** and **Last Minute
ENGINEERS.com**. Source page, retrieved for provenance documentation:

- **Last Minute Engineers – ESP32 Pinout Reference** by Amrit Prabhu:
  <https://lastminuteengineers.com/esp32-pinout-reference/>
- The page identifies the diagram as a popular **30-pin ESP32 devkit v1** board:
  <https://lastminuteengineers.com/wp-content/uploads/iot/ESP32-Pinout.png>

The unchanged operator-provided file is preserved here, with its source watermark intact:

- [ESP32 devkit v1 pinout reference](esp32-devkit-v1-pinout-reference.png)
- Original filename: `ESP32-Pinout.png`
- PNG, 727 × 508 pixels, 39,996 bytes
- SHA-256: `B4844255477050DB07BC4DAEC128F7FE01A1B5DF3544A2686DFB20BB7F57B33D`

That source page states an `all rights reserved` copyright notice; no redistribution licence was
established in this record. Inclusion of the operator-provided image does not establish a right to
redistribute it. The source/watermark is retained; confirm permission or replace this file with an
appropriately licensed equivalent before external/public distribution.

![ESP32 devkit v1 pinout reference](esp32-devkit-v1-pinout-reference.png)

That illustration is **not** a NodeMCU-32S product schematic, does not establish the actual board
revision and does not prove any external wire route. The module name `ESP-WROOM-32` visible in such
an illustration does not prove a NodeMCU-32S carrier identity. Use the actual silkscreen
`GPIO26`, `GPIO25`, `GPIO22`, `GPIO34`, `GPIO27`, `3V3`, `VIN`/5 V and `GND` labels instead.

## Yankivo-specific wiring remains a separate checklist

Do not mix Raspberry Pi GPIO-designation text with physical pin numbers. For this project, the
NodeMCU **GPIO number** comes from its own physical label, and the Voice HAT **physical header
number** comes from the header position and AIY V1 board documentation, not the Raspberry Pi chip
GPIO number printed next to that position.

| Signal | Actual required NodeMCU GPIO label | Required Voice HAT physical position |
| --- | ---: | ---: |
| BCLK | GPIO26 | 12 |
| LRCLK / WS | GPIO25 | 35 |
| DOUT | GPIO22 | 40 |
| DIN | GPIO34 | 38 |
| AMP_ENABLE | GPIO27 | 36 |
| 3V3 | 3V3 | 17 |
| GND | GND | 6 |

The operator reports correcting an incorrect pinout-based wiring arrangement while unpowered on
2026-11-26. The subsequent operator report directly checked these seven routes, found the
microphone service cable installed, and observed both speaker terminals connected to the separate
BTL outputs with no loose conductor/visible short. These are operator observations, not DMM,
voltage, speaker/microphone or firmware verification.

The operator also reported a changed power route: one USB 5 V/2 A supply at the NodeMCU USB input,
and NodeMCU VIN/5 V routed to HAT **physical pin 2 only**, with pin 4 unused. The operator then
directly confirmed this NodeMCU-VIN/HAT-pin-2 arrangement. No second independent external supply
has been explicitly confirmed disconnected after that report, and powered-off rechecking of the
complete new power layout has not been explicitly confirmed. This report does **not** establish
present power state, electrical adequacy, or permission to energize/test. It supersedes the earlier
`USB only; no VIN route` as an assembly description; retain the historical date on the earlier
observation. The 2 A rating does not meet a ≥3 A external-supply rating if that requirement applies,
and no VIN voltage is measured.

Keep power disconnected while applying reference/document changes. Reconnecting power or beginning
a microphone/tone run requires explicit authorization covering the current VIN->pin 2 arrangement.
Pin readback, CRC-valid PCM or an ESP-IDF success value cannot ratify a wiring change after the fact.
