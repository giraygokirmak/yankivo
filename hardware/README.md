# Hardware and wiring

## Reference images and limits

Pin-numbering illustrations and their provenance limits are indexed in
[references/README.md](references/README.md). They are documentation aids, **not** photographs of
the actual assembly, board-specific electrical schematics or physical-response evidence. Do not
treat a Raspberry Pi diagram's GPIO designation as its physical header number. Follow the actual
NodeMCU silks and [operator inspection checklist](h0-physical-inspection.md). Wiring must be
verified against the physical board before power is applied; a visual check is not an electrical
or acoustic pass.

## Target hardware

- NodeMCU-32S based on the ESP32-WROOM
- Google AIY Voice HAT V1
- ESP32-S3-DevKitC-1 N16R8 (`n16r8` branch: firmware ported/flashed, physical audio/wake
  validation still open)

The `n16r8` branch adds a separate target pin map and SVG diagram:
[esp32-s3-devkitc-1-n16r8.md](esp32-s3-devkitc-1-n16r8.md) and
[esp32-s3-devkitc-1-n16r8-pinout.svg](esp32-s3-devkitc-1-n16r8-pinout.svg). Reference images:
[ESP32-S3-DevKitC-1 N16R8 pin definitions](esp32-s3-devkitc-1-n16r8-pin-definitions.jpg) and
[AIY Voice HAT V1 40-pin header](aiy-voice-hat-raspberry-pi-40pin-header.jpg). The NodeMCU table
below remains the reference for the currently deployed firmware; do not mix the two GPIO maps.

Use [h0-physical-inspection.md](h0-physical-inspection.md) for the required physical checklist.
The approved power route is one USB 5 V/2 A supply at NodeMCU, with NodeMCU VIN/5 V routed to HAT
physical pin 2 only. Do not combine USB power with a second external supply.

> The mapping below is the project wiring reference, not a tested PCB schematic or production
> approval. Verify the board revision and signal directions before applying power.

## NodeMCU-32S ↔ Voice HAT

| NodeMCU-32S | Voice HAT physical pin | Function | Direction |
| --- | --- | --- | --- |
| GPIO26 | Pin 12 | I2S bit clock (`BCLK`) | ESP32 → HAT |
| GPIO25 | Pin 35 | I2S word clock (`LRCLK` / `WS`) | ESP32 → HAT |
| GPIO22 | Pin 40 | I2S data output (`DOUT`) | ESP32 → MAX98357A |
| GPIO34 | Pin 38 | I2S data input (`DIN`) | Microphone → ESP32 |
| GPIO27 | Pin 36 | Amplifier enable/shutdown control | ESP32 → HAT |
| 3V3 | Pin 17 | 3.3 V rail | Power |
| VIN / 5V | Pin 2 **or** 4 | HAT 5 V supply | Power |
| GND | Pin 6 | Common ground | Power |

## Names for firmware pin definitions

| Constant | GPIO | Note |
| --- | ---: | --- |
| `I2S_BCLK` | 26 | ESP32 output |
| `I2S_LRCLK` | 25 | ESP32 output |
| `I2S_DOUT` | 22 | Serial data to the amplifier |
| `I2S_DIN` | 34 | Input only; serial data from the microphone |
| `AMP_ENABLE` | 27 | Verify the active level for the board revision |

Both I2S data directions are used. Clock sharing, the full-duplex data path and the microphone
board's phase/slot settings must be validated separately.

## Safety and validation

- Make power connections with both boards unpowered.
- Use **only one** power path and **only one** of physical pins 2 and 4 for the 5 V supply.
- Do not confuse 3.3 V signals with 5 V power; do not apply 5 V to GPIO pins.
- Never ground the BTL speaker negative terminal (`SPKR-L-`).
- GPIO34 is input-only; it cannot be used for amplifier control or data output.
- Before first power-up, check for shorts between VIN/5V and GND, and between 3V3 and GND.
- Validate microphone, amplifier and speaker independently before testing two-way audio.

## Planned technical outputs

- Schematics and wiring diagrams for the relevant board revisions
- Speaker power and power-supply budget
- Ground and power placement for noise/EMI control
- Enclosure, microphone opening, and speaker mounting
