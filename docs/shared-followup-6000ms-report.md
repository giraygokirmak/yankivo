# Shared 6000 ms follow-up and 12-turn physical test report

Date: 2026-12-25. This report records the controlled physical validation of the shared
6000 ms no-speech follow-up behavior (source change after `ff676ec`) and a 12-turn physical
run on the flashed image. It is a separate regression record; it does not replace the
end-user product acceptance in [product-acceptance.md](product-acceptance.md). No upstream
transcript, answer text, endpoint or credential is reproduced here.

## Image and contract under test

- Application image: 976,192 bytes (`0xee540`), SHA-256
  `E6FFC214C18B86CDCD043E81F8D0DD2047564E2C09F96E76554D35CC283C265E`, app-only flashed at
  `0x10000` (`Hash of data verified`); NVS was not erased and the legacy stored timeout was
  imported without altering other settings.
- Device after flash: `configured=true`, `silence_ms=1000`, no `followup_ms` output field.
  The former separate adjustable follow-up timeout is removed from the model, panel POST and
  serialized output; only one narrow read-only stored/backup import skips a single valid old
  `followup_ms` value (0–15000).
- Initial panel/wake capture and every automatic follow-up share the no-speech limit
  `STT_RECORD_NO_SPEECH_MS=6000`, inclusive of microphone warm-up. A follow-up opens only after
  successful `audio_playback_finish()`/`PIPE: done`, not after the TTS HTTP request or its final
  data packet. With no speech, the turn closes locally at 6000 ms without an STT request.
  Once speech is accepted, its end is governed by the separate `silence_ms` (here 1000 ms).
- While a follow-up waits for speech, the upload worker keeps a bounded 1152 ms pre-roll plus
  any unconfirmed active blocks and trims only older leading silence from the 40 KiB ring; after
  speech is accepted no PCM is trimmed. `captured` is retained/uploaded PCM; `ms` is the elapsed
  observation window.

## Host verification

Host-only, unsanitized MinGW GCC 16.2.0 build: **12/12 CTest PASS** on 2026-12-25
(`llm_test_followup` includes production VAD/ring-trim extraction and playback-finish-before-DONE
source ordering; `llm_test_followup_extra` covers narrow legacy import/rollback, new-POST
rejection, credential/extra/silence retention and output omission). Embedded portal JavaScript
passed syntax checking. These are software checks only; physical evidence is below.

## Accepted physical runs (same flashed image)

Playback-completion cue: the host laptop speaker supplied the question and the laptop
microphone witnessed it; real configured STT, LLM and TTS providers produced every answer.
Each question was played **1000 ms after** the successful `PIPE: done` playback-completion log.

| Run | Result |
| --- | --- |
| First four turns, then silent fifth window | 4 answers; captures `speech=1`, HTTP 200 STT, `dropped=0`, exact `captured == pcm`: 91200, 110144, 134720, 109760 bytes. Fifth silent window closed locally at `ms=6000 speech=0 dropped=0 ended=2`, no fifth STT upload (`captures=5 uploads=4`), `FOLLOWUP: closed without speech`; 37184 bytes of leading silent PCM retained. Handoff 5 ms and first PCM 36 ms. |
| Silent 6000 ms control | Closed locally at exactly 6000 ms with no extra STT request; fresh `POST /api/stt-test/record/start` accepted 202 after returning to `idle`. |
| Stop control | During a delayed follow-up STT upload, Stop returned 202; no second LLM/TTS answer (`playback_count=1`), `FOLLOWUP: closed without speech`, WakeNet restored, fresh start accepted 202. |
| **12-turn run** | **12/12 answers, 12 automatic handoffs, no early cut.** All 12 captures had `speech=1`, `ended=1`, `dropped=0`, HTTP 200 STT, and `captured == uploaded pcm`. A final silent follow-up closed locally at exactly `ms=6000 speech=0 dropped=0 ended=2` with no 13th STT upload (`captures=13 uploads=12`). |

### 12-turn timing detail

The 12-turn run alternated two continuous-speech WAV stimuli (1650 ms `followup.wav` and
2340 ms `followup-third.wav`). There was no internal low-energy pause in the active span, so
closing before the speaker write finished would be an early cut. Capture close occurred
**610–1140 ms after** the speaker write finished in every turn; none closed early.

| Turn | WAV | Capture ms | WAV file ms | WAV active end ms | Capture minus WAV file ms | After speaker write finish ms | Captured / uploaded PCM | Dropped | Answer playback ms |
|---:|---|---:|---:|---:|---:|---:|---|---:|---:|
| 1 | followup | 3530 | 1650 | 1460 | 1880 | 828 | 112960 / 112960 | 0 | 4144.7 |
| 2 | followup-third | 4160 | 2340 | 2180 | 1820 | 828 | 133120 / 133120 | 0 | 9276.3 |
| 3 | followup | 3480 | 1650 | 1460 | 1830 | 907 | 111104 / 111104 | 0 | 1253.8 |
| 4 | followup-third | 3990 | 2340 | 2180 | 1650 | 610 | 125824 / 125824 | 0 | 4829.7 |
| 5 | followup | 3490 | 1650 | 1460 | 1840 | 891 | 111104 / 111104 | 0 | 7105.3 |
| 6 | followup-third | 4510 | 2340 | 2180 | 2170 | 1140 | 142464 / 142464 | 0 | 7337.5 |
| 7 | followup | 3740 | 1650 | 1460 | 2090 | 1078 | 119680 / 119680 | 0 | 4237.6 |
| 8 | followup-third | 3950 | 2340 | 2180 | 1610 | 641 | 125504 / 125504 | 0 | 7859.9 |
| 9 | followup | 3460 | 1650 | 1460 | 1810 | 875 | 110720 / 110720 | 0 | 1242.2 |
| 10 | followup-third | 4170 | 2340 | 2180 | 1830 | 828 | 133440 / 133440 | 0 | 6327.4 |
| 11 | followup | 3390 | 1650 | 1460 | 1740 | 813 | 108480 / 108480 | 0 | 1242.2 |
| 12 | followup-third | 4210 | 2340 | 2180 | 1870 | 812 | 133824 / 133824 | 0 | 1381.6 |

Short-WAV captures were 3390–3740 ms (mean 3515 ms); long-WAV captures were 3950–4510 ms
(mean 4165 ms). Every turn logged `FOLLOWUP: accepted playback-to-task_ms=5` and
`audio first-block handoff_ms=36`; the next speaker start after `PIPE: done` was 1000–1032 ms.
All 24 playback-finish lines (`TTS-PLAY`, including heartbeat/thinking audio) reported
`dma_ovf=0 result=0`; one `THINK` interval took 98.7 s and affected only answer latency, not
capture duration. Answer playback (TTS samples) was 1.24–9.28 s.

## Rejected iterations during this change

These runs are not acceptance evidence and were fixed before the accepted runs:

- `four-turn-1798217600402218700`: the silent 6000 ms fifth window overflowed the 40 KiB ring
  and logged `dropped=472`.
- `four-turn-1798217924983587800`: premature pre-roll trimming before speech confirmation
  produced `captured != pcm` (`111360` vs `109184`, `133120` vs `132224`, `110080` vs
  `108864`).
- The bounded pre-roll, pending-active-block guard and retained-PCM `captured` accounting fixed
  both; only the final passing runs above are counted.

## Scope limit

The first turn of each physical run was started with `POST /api/stt-test/record/start` instead
of the wake word. The wake/chime code path was not changed and its original operator acceptance
remains recorded in [product-acceptance.md](product-acceptance.md), but wake/chime physical
detection was not re-tested in this increment. This is a controlled physical regression, not a
claim of arbitrary-length soak, all-acoustic-provider guarantee, or broad new end-user
acceptance.

Evidence artifacts (serial logs, per-run JSON, timing analysis and Turkish working report) are
not committed to this repository because they may contain private speech/raw recordings; they
remain in the external task work directory associated with this test.
