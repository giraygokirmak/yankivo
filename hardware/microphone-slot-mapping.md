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

The operator states both microphones work and defers more direction experiments. This decision does not independently verify physical microphone origin, I2S wiring, meaningful PCM alignment or intelligible speech. H1 remains **FAIL / OPEN** for its still-unmet independent acceptance evidence; this record is not an H1 acceptance waiver.

**2026-12-16 operator update:** the operator confirmed continuing with this convention
(slot 0 = right, slot 1 = left) and stated that no further mapping trial is needed.

Current development is authorized as **H1b preparation**: host-testable filtered 16 kHz mono conversion, bounded visible-overrun ring and fixed-parameter energy VAD. Hardware acceptance remains separate: real filtered/alias/intelligibility evidence, sustained converted transport and device-side VAD/overrun timing still need their respective observations. There is no real upstream API use from this document change and no implicit new audio/flashing authorization.
