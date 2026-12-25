# Digital microphone slots

**Disposition date:** 2026-11-26.  
**Evidence class:** OPERATOR DECLARATION / configuration convention, not a blind physical-response measurement.

The operator assigns the I2S microcontroller input slots as follows for subsequent development:

| Literal I2S input slot | Development microphone label |
| --- | --- |
| `0` | physical **right** microphone |
| `1` | physical **left** microphone |

`SEQUENCE 0` selects the right-labelled digital slot; `SEQUENCE 1` selects the left-labelled slot. It does not select mono WAV output unless retained as that selected diagnostic artifact. Simultaneous capture keeps both slots. The selected mono signal is replayed on **both physical speaker output channels**; slot selection is not a speaker-left/right selection.

This is the operator-approved working assignment and supersedes the policy of not choosing a working direction. It does not rewrite archived reports/raw bytes or erase the `blind-slot-probe-01` result: that run's pre-disclosure overall levels were too similar to support an assistant physical identification. The raw finding remains `INDETERMINATE_NO_SLOT_SELECTED` as of that analysis.

The operator stated both microphones work and deferred more direction experiments. At this original
diagnostic date the decision did not independently verify origin, wiring, alignment or intelligible
speech, and H1 retained its FAIL/OPEN historical disposition. **Update (2026-12-25):** actual
slot-0 physical wake/capture/STT and the complete spoken-response flow are now accepted by the end
user; see [final product acceptance](../docs/product-acceptance.md). The raw blind-probe and H1
records remain historical, and no further direction experiment is requested.

**2026-12-16 operator update:** the operator confirmed continuing with this convention
(slot 0 = right, slot 1 = left) and stated that no further mapping trial is needed.

**Historical H1b note:** the preparation step covered host-testable filtered conversion, bounded
ring and fixed-parameter VAD. The deployed speaker/microphone/STT chain is now physically accepted;
unused FIR/VAD helpers have separate host-only coverage. The earlier no-request/no-flash note
governs that 2026-11-26 documentation change only.
