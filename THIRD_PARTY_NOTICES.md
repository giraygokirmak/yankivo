# Third-party notices

Yankivo itself is distributed under the repository [MIT License](LICENSE). The following notices
cover third-party software or model identifiers explicitly used by the firmware build. ESP-IDF and
transitively resolved components carry their own notices in their installed distributions; retain
those notices with any binary or component redistribution.

## ESP-SR / WakeNet10 / “Alexa”

- Component: `espressif/esp-sr`, version **2.6.2**, pinned in `firmware/main/idf_component.yml` and
  `firmware/dependencies.lock`.
- Source: <https://github.com/espressif/esp-sr>
- Model: **`wn10_alexa`**, supplied by the ESP-SR model package and embedded in the application image (`srmodels.bin`). Historical WakeNet9s selection **`wn9s_hijason`** is no longer selectable by the current configuration. Runtime code checks the model name, API compatibility, the `p1` model metadata and wake phrase rather than accepting an arbitrary model.
- Wake phrase: **Alexa** (historical WakeNet9s phrase **Hi, Jason**). The phrase is an unmodified pre-trained ESP-SR model selection, not
  Yankivo training, fine-tuning or custom model creation.
- Component licence notice:
  <https://github.com/espressif/esp-sr/blob/master/LICENSE>

### ESPRESSIF MIT License

Copyright (c) 2018 ESPRESSIF SYSTEMS (SHANGHAI) PTE LTD

Permission is hereby granted for use on all ESPRESSIF SYSTEMS products, in which case,
it is free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including
without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the Software is furnished
to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or
substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

Espressif's wake-word warning states that wake-word product names, logos and brands belong to
their respective owners, that examples do not imply affiliation or endorsement, and that relevant
rightsholder authorization may be necessary for commercial use. This inclusion does not imply an
endorsement by any wake-word trademark owner. No separate rights assertion about “Alexa” (or the historical “Hi, Jason” selection) is
made here beyond the model provenance and that upstream warning.

## OpenAI-compatible HTTP APIs / OpenClaw

OpenClaw is an external runtime service, not a library bundled in this repository. The device
communicates using its ordinary HTTPS/JSON `POST /v1/chat/completions` API. No OpenClaw source,
Gateway binary or plugin code is copied or redistributed here; no licence ownership is transferred
by an HTTP API call.

## Host test FFT code

`tools/host-test/kissfft/` retains its upstream copyright, `COPYING` and `BSD-3-Clause.txt` files.
That library is used by host audio analysis/tests, not as the active production capture filter.
