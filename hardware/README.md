# Hardware and wiring

## Reference images and limits

Pin-numbering illustrations and their provenance limits are indexed in
[references/README.md](references/README.md). They are documentation aids, **not** photographs of the
actual assembly, board-specific electrical schematics or physical-response evidence. Do not treat a
Raspberry Pi diagram's GPIO designation as its physical header number. Follow the actual NodeMCU
silks and [operator inspection checklist](h0-physical-inspection.md). The operator's 2026-11-26
incorrect-pinout/corrected-wiring report supersedes the earlier generalized apparent-correct review.

## Target hardware

- NodeMCU-32S based on the ESP32-WROOM
- Google AIY Voice HAT

For the required physical checklist, use [h0-physical-inspection.md](h0-physical-inspection.md).
H0 is **closed** by operator confirmation on 2026-12-16. The historical record below remains:
the operator disclosed wrong-pinout-based earlier wiring on 2026-11-26, then reported unpowered
correction and traced all seven required routes. BTL and the service cable were reobserved. The
reported power route is a single USB 5 V/2 A supply at NodeMCU, with NodeMCU VIN/5 V to HAT
pin 2 only; this is not the earlier USB-only/no-VIN assembly. Earlier open notes about exact
board revision, LED identity/polarity, physical acoustic response and H1 trigger are retained
as historical record and are not rewritten into measured evidence; no image or operator visual
check is an electrical/acoustic pass.

> The following mapping documents the planned wiring from the project notes. It is not a
> tested PCB schematic or a production approval. Verify the board revision and signal
> directions before applying power for the first time.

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

Both I2S data directions are used in this wiring. The driver design must separately validate
clock sharing, the full-duplex data path, and the microphone board's phase/slot settings.

## Safety and validation

- Make power connections with both boards unpowered.
- Use **only one** of physical pins 2 and 4 for the 5 V supply.
- Do not confuse 3.3 V signals with 5 V power; do not apply 5 V to GPIO pins.
- Never combine USB power with an external VIN/5 V supply in Phase 1. Select exactly one power source.
- GPIO34 is an input-only pin; it cannot be used for amplifier control or data output.
- Before first power-up, check for shorts between VIN/5V and GND, and between 3V3 and GND.
- Validate the microphone, amplifier, and speaker independently before testing two-way audio.

## Planned technical outputs

- Schematics and wiring diagrams for the relevant board revisions
- Speaker power and power-supply budget
- Ground and power placement for noise/EMI control
- Enclosure, microphone opening, and speaker mounting
