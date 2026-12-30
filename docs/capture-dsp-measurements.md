# Capture path DSP measurements (software evidence only)

Scope: software measurements of the shared 36-tap Q15 FIR + 3:1 single-slot capture
path on the ESP32 device, plus host-only synthetic and analytic checks. These are
**software evidence only**; they are not an acoustic, physical-microphone,
calibrated-quality, or H1/H1b acceptance result. All device runs used the same
extraction geometry and 20-word stimulus set for old/new comparisons.

## Fixed design and scale contract

- Production input is signed PCM16 in bits 31:16 (`pcm16 << 16`); each selected
  slot is clipped symmetrically to `AUDIO_DSP_INPUT_LIMIT = 32767 << 16 = 2147418112`.
- Only the selected slot is filtered and decimated by 3. Single-slot output uses
  one combined rounded half-away-from-zero `/2^31` to S16. The legacy stereo host
  wrapper sums both branches and uses a rounded `/2^32` equal-weight average.
- 36-tap Q15 symmetric equiripple FIR, passband 0..4000 Hz, stopband 8000..24000 Hz,
  coefficient sum 32768. `design_audio_dsp.py --check` matches all 36 taps.
- Analytic response (`docs/capture-dsp-design.json`, software only): passband
  peak-to-peak ripple 0.0915 dB; worst stopband gain -58.82 dB at 8 kHz; group delay
  ~17.5 samples at 48 kHz (~0.36 ms). The first transient outputs for constant 1000
  are `-3, -13, 24, -25, -45, 500, 1045, 1025, 976, 1013, 1003, 1000`, documenting
  the startup prefix and initial attenuation. No group-delay compensation is added.
- Candidate comparison (`docs/capture-dsp-candidate.json`, host analytic only): a
  96-tap 6500 Hz-passband design has 0.070 dB ripple, -59.57 dB stopband, ~0.99 ms
  delay, sum 32766; it was not selected because it doubles taps and measured
  on-device CPU budget is already tight. No on-device CPU result is claimed for
  the unbuilt wider candidate.

## Device measurements: final C implementation

Final source: `firmware/main/audio_dsp.c` (pure C symmetric 18-product shared loop;
no assembly helper), `-Werror` ESP-IDF v5.4.1 MinSizeRel build. The source was built
twice from the same final source: the controlled 20-word run used image `yankivo.bin`,
977104 bytes, SHA-256 `12D2FA99CD8D6261FDCCC53465F645B029F81F28BFC00BBBBAC3183FC8E179E2`;
the repeated-session soak used `yankivo.bin`, 977104 bytes, SHA-256
`CED43E68D898A7660E433B21BE928F515160A900C852D59612B3A34E156B4B00`. After correcting
one comment-only overflow figure in the source, the clean `-Werror` rebuild produced
`yankivo.bin`, 977104 bytes, SHA-256
`3C312081489C4FC90E165D34F1B4B7B3A89C4F9B3F21ADF2AEE389226C61A758`, which was flashed;
the executable code and all measurements are identical to the soak build (comment-only
source change; embedded build metadata differs). CPU is 240 MHz
(`CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=240`, no dynamic PM).

| Measurement | Result | Note |
|---|---:|---|
| Conversion CPU per 10 ms block, `CAP-DSP: us=...` | Controlled 20-word run: min 342, p50 348, p90 364, p95 408, p99 515, mean 356.46 us over 7632 logged blocks in 40 sessions, max 936 us, 94 blocks >500 us (27 sessions >500 us). Final-image soak: min 342, p50 347, p90 392, p95 441, p99 532, mean 359.78 us over 53374 blocks in 161 sessions, max 1355 us, 1036 blocks >500 us (109 sessions >500 us). | Median is below 500 us, **but maximum exceeded 500 us in both runs**; the hard `<500 us maximum` requirement is NOT met by this implementation. `CAP-SES max_us` matched the per-block maximum (soak max 1355 us). |
| Capture task stack watermark | Controlled: min 5656, max 9536 bytes free. Final soak: min 5656, max 9468 bytes free (`CAP-SES stack`) | `uxTaskGetStackHighWaterMark(NULL)` at capture-session end; includes one capture context class (~5656 B, short sessions) and another class (~9388-9536 B, longer sessions). This is the recorded capture task watermark, not a new margin claim. |
| DMA overflow count | sum 0 over all final-image sessions; every `CAP-SES ovf=0` | Controlled run: 7830 session blocks (~78.3 s). Final soak: 615.1 s wall (87 repeated record cycles, 161 capture sessions), 53374 captured 10 ms blocks = 533.7 s of captured audio, overflow sum 0. The soak is repeated sessions because the portal recording limit is 30 s/session; it is **not a continuous single 10-minute capture**, so the strict continuous-capture interpretation is not established, while the full 10-minute wall interval with 533.7 s captured audio has zero DMA overflow. |
| Static RAM delta | `.dram0.data` +64 B (0x52f0 vs old 0x52b0); `.dram0.bss` +0 B (0x5d40 vs 0x5d40); `.iram0.text` +4896 B (0x16def vs old 0x15acf = +0x1320) | Map comparison against old `ff676ec` build; converter is a stack-local 288-byte session object. DRAM data increases +64 B, within +512 B, but `IRAM_ATTR` places FIR/converter code in internal SRAM: total static internal SRAM data+code delta is +4960 B, which exceeds +512 B if IRAM text is counted. Both figures are reported rather than hiding the IRAM placement. |
| Flash/binary delta | `yankivo.bin` 977104 vs old 976208 = +896 B | `+0.88 KiB` (`+0.90 KB`) binary delta, within +2 KiB budget. Map section deltas: `.iram0.text` +4896 B (see RAM row), `.flash.text` 0xadad4 vs 0xae9d8 (-3844 B), `.flash.rodata` 0x24784 vs 0x24864 (-224 B). The binary budget is met; the IRAM placement shift is explicit. |

## Old/new controlled 20-word comparison

Stimulus: same 20 Turkish words, `tools`/harness proxy forwarding uploads to the real
STT endpoint in `tr`, gain 2.0, same COM7/speaker geometry. Old captures are from
`ff676ec`; final new captures are the final C build above. STT text is normalized
(lowercase, Turkish diacritics folded, punctuation/whitespace removed) before
Levenshtein character edits; no-recognition is reported both as local `no_speech`
and direct STT status/empty text.

| Metric | Old path (no FIR) | Final new FIR path | Delta |
|---|---:|---:|---:|
| Captured WAV mean speech RMS (S16) | 109.61 | 98.30 | -11.31 RMS, -0.946 dB (`20*log10(98.30/109.61)`) |
| Captured WAV median RMS | 100.28 | 93.64 | -6.64 RMS |
| Character edits / characters | 29 / 112 | 29 / 112 | 0 edits |
| CER | 0.2589 | 0.2589 | 0.0000 |
| Direct STT non-200/empty | 0 / 20 | 0 / 20 | 0 |
| Device local `no_speech` (STT upload still returned text) | 5 / 20 | 8 / 20 | +3 |
| Captured WAV files | 20 | 20 | complete set |

The low absolute speech RMS (~30-200) and occasional local `no_speech` are harness/
stimulus limitations, so the comparison is advisory and not a calibrated speech-quality
metric. The RMS reduction is consistent with the FIR's measured startup/frequency
response and not compensated.

## 10-turn continuous follow-up physical test (software evidence only)

Date: 2026-12-26. Firmware: the final comment-only rebuild/flashed image above
(`yankivo.bin` 977104 B, SHA-256
`3C312081489C4FC90E165D34F1B4B7B3A89C4F9B3F21ADF2AEE389226C61A758`). This is an
operator-side acoustic functional check, **software/device evidence only**, not a
calibrated acoustic or H1/H4 acceptance result.

Method: one run starts turn 1 via `POST /api/stt-test/record/start` (replacing only wake-word
detection); turns 2..10 are automatic firmware follow-ups after each successful `PIPE: done`
playback teardown, with no new wake phrase or chime. After a 1000 ms host delay, the laptop
speaker plays `followup.wav` (1650 ms) and `followup-third.wav` (2340 ms) alternately on the
same COM7/speaker geometry. After turn 10, no speech is played and the final follow-up must
close locally at 6000 ms without an STT upload. Run three times to check repeatability.

| Run | Answers / automatic handoffs | Final silent window | Turns lossless (`captured == uploaded`, `dropped=0`) | STT PCM-ring drops | `CAP-SES ovf` sum | TTS playback `dma_ovf` events |
|---|---:|---|---:|---|---:|---|
| 1 (`ten-turn-1798296413021333300`) | 10 / 10 | 6000 ms, speech=0, dropped=0, local close | 9 / 10 | turn 5: 111040 captured -> 82880 uploaded, `dropped=88` | 0 | 117, 59, 2 on three TTS-PLAY lines |
| 2 (`ten-turn-1798296746280325400`) | 10 / 10 | 6000 ms, speech=0, dropped=0, local close | 8 / 10 | turn 7: 111104 -> 57344, `dropped=168`; turn 9: 109760 -> 100800, `dropped=28` | 0 | none |
| 3 (`ten-turn-1798296911028731500`) | 10 / 10 | 6000 ms, speech=0, dropped=0, local close | 10 / 10 | none | 0 | none |

Across all three runs: **30/30 answers and 30/30 automatic follow-up handoffs completed**,
every answer reached STT/LLM/TTS HTTP 200 and audible playback, all 10 turns had `speech=1`
and `ended=1`, and all three final silent windows were 6000 ms with no STT request. Every
capture session reported `CAP-SES ovf=0` (no I2S/DMA capture overflow).

The clean third run recorded 4424 `CAP-DSP` blocks: min 342, p50 349, p95 405, p99 516,
max 773 us, 54 blocks >500 us; answer playback ranged 476.0-9578.2 ms. All three runs had
capture stack watermarks 5624-9640 B. Across the three runs, occasional per-block CAP-DSP
values above 500 us remain, consistent with the hard CPU-budget limitation recorded above.

**Known limitation exposed by the 10-turn test:** in 2 of 3 runs, the 40 KiB STT PCM ring
overflowed during upload (`dropped=88` once; `dropped=168` and `dropped=28` once) even though
all answers still completed with HTTP 200. This is an STT capture-ring/upload scheduling loss,
not a `CAP-SES` DMA overflow and not a failure of the FIR scale/state contract. It means a
lossless 10-turn result is not yet repeatable across runs; only run 3 was fully lossless.
The separate TTS playback `dma_ovf` values in run 1 are on the playback path, outside the
capture converter, and did not prevent any response.

## 2026-12-27 stability increment: wake memory, lossless STT, uninterrupted answer playback

Date: 2026-12-27. Working tree on top of `a475bc0`; final image `yankivo.bin` 979360 B,
SHA-256 `8DBC99C491A5B4E3A8388920AB6CCB12A2AD766A2BF975BDDAE26CD56899DFE2` (ESP-IDF v5.4.1
`-Werror` fresh build, host `ctest` 11/11 PASS, `design_audio_dsp.py --check` PASS). Software/device
evidence only, not a calibrated acoustic or H1/H4 acceptance result.

### Changes

- **Wake-word `"memory"` failure** (`STT isteği başarısız: Cihazda yeterli bellek yok.`,
  `error:"memory"`): the wake path's chime playback creates a persistent 3 KiB RX-drain task and
  the 80 KiB STT ring sized before it left too little contiguous heap for the 12 KiB upload worker.
  The wake chime now plays before the heap-aware ring sizing. The STT ring chooses the largest
  candidate from `{131072, 98304, 81920, 65536, 49152, 40960}` that fits both free heap
  (49,152 B reserve) and the largest free block (`STT_RECORD_NET_STACK + 4096 + 2048` reserve),
  retrying smaller sizes when ring/task creation fails; alloc failures log `STT-REC: alloc failed
  part=text` / `part=ring-task`. The 192 KiB legacy capture arena is now allocated lazily so normal
  STT/TTS operation has ~190 KiB more heap.
- **Capture path**: the per-block `CAP-DSP: us=` serial line was removed from the production
  capture loop (it could itself disturb 10 ms pacing); the session summary `CAP-SES: blocks=...
  max_us=... stack=... ovf=...` retains the maximum conversion CPU. The shared 36-tap Q15 FIR + 3:1
  single-slot converter contract is unchanged.
- **STT upload**: streaming upload uses 4096-byte socket writes and logs `STT-UP: bytes= writes=
  open_ms= write_ms= write_max_ms= read_ms= total_ms=` so socket stalls are visible separately from
  capture drops.
- **Answer playback**: the streaming answer is decoded/written by a pinned task (`ykv_pipeplay`,
  core 1, priority 19; manual `/api/tts-test/play` uses `ykv_ttsdec` with the same pinning) and the
  full-duplex RX drainer `product_rx` is pinned to core 0 (priority 20). The raw WAV ring picks the
  largest candidate from `{98304, 81920, 65536, 49152, 40960, 32768, 24576, 16384}` that fits the
  largest free block, retrying on allocation/task-create failure; it primes to
  `capacity - capacity/7` (~85%) before the first sample plays. Telemetry: `PIPE: tts-ring`, `PIPE:
  play-feed ring= prime_ms= feed_wait_ms= feed_wait_n= feed_block_ms= feed_block_n=`, and
  `TTS-PLAY: ms= dma_ovf= dma_active= result=`. The decode task exits the receive loop promptly at
  EOF (0/5 ms slices, no 50 ms empty-ring wait after the provider ended); previously the idle wait
  let the TX completion-pointer queue fill with stale entries, so the teardown write overlapped an
  idle pointer eviction (reported as `dma_active`) and added ~30-45 ms to every answer playback.
- **Wi-Fi/TCP tuning** (unchanged committed values): `CONFIG_LWIP_TCP_MSS=1200`,
  `CONFIG_LWIP_TCP_RTO_TIME=500` in addition to the existing 16 KiB window/mailbox settings.

### Human-recorded speech corpus

The PC-TTS test clips were replaced with real human speech: `hf-internal-testing/librispeech_asr_dummy`
clean validation rows (16 kHz FLAC converted to 24 kHz mono S16) under
`D:\yanviko-work\ykv-human-test-20261227\clips\human-01..10.wav` with reference text and metrics in
`clips/manifest.json` (single speaker 1272, active spans 3.1-5.1 s, longest internal low gap
70-440 ms). Harness: `ten_turn_human_test.py` (same physical COM7/laptop-speaker path; status
thread also records transcript/answer; playback gate requires `dma_active==0`, `result==0`,
`llm==200`, `tts==200`, and `play_ms` within `expected_play_ms - 150 .. + 350`, where
`expected_play_ms = samples/48`; the earlier wide gate hid multi-hundred-ms stalls).

**Known limitation:** the device STT is configured for Turkish (`speaches-ai/piper-tr_TR-dfki-medium`,
`language:"tr"`), so English LibriSpeech transcripts come back garbled and the LLM answers "Bunu da
anlamadım". Capture completeness, playback timing and DMA counters remain valid; transcript WER is
not meaningful with this STT configuration.

### v16 physical 10-turn runs (`human-ten-turn-1798358056837287900`, `human-ten-turn-1798358202877093500`)

| Run | Answers / automatic handoffs | Turns lossless (`captured == uploaded`, `dropped=0`) | Final silent window | Answer playback `dma_ovf` / `dma_active` | `play_ms - expected_play_ms` |
|---|---:|---|---|---|---|
| 1 | 10 / 10 | 10 / 10 | 6000 ms, speech=0, dropped=0, local close | 0 / 0 on all 10 | -16.8 .. -7.5 ms |
| 2 | 10 / 10 | 10 / 10 | 6000 ms, speech=0, dropped=0, local close | 0 / 0 on all 10 | -15.9 .. -9.8 ms |

Across both runs: 20/20 turns lossless with `CAP-SES ovf=0` (15841 captured 10 ms blocks across 24 sessions,
session max_us 516-826 us), answer rings 32-64 KiB with `prime_ms` 39-94 ms and `feed_wait_ms=0` on every 1-2 s
answer, all STT/LM/TTS HTTP 200, all follow-ups accepted 5-6 ms after playback completion. Note
that these answers were short (typically one TTS piece) so the ring was not exercised against a
provider stall; the previously measured ~700 ms provider stall case remains covered by the ring
sizing/prime logic, not by a new long-answer run.

### Wake-word check on v16 (`wake-test-1798358881314850400`)

Historical WakeNet9s measurement (pre-WakeNet10 switch): WakeNet `Hi, Jason` was detected from the laptop speaker, `WAKE-TONE: blocks=12 ms=181 result=0`,
`STT-REC: ring bytes=65536 free=43972`, upload HTTP 200 for the 6000 ms silence window (no speech
after the wake phrase in this run), silent local close and WakeNet re-arm, with no `memory` error.
Acoustic detection from the fixed laptop speaker is marginal (one detection across several
attempts/clip gains); phrase/voice sensitivity was already observed earlier.

### Historical v12-v15 findings superseded by v16

- v12 human run 2: turn 7 `dma_active=1`/gap +252 ms, turn 9 +659 ms (loose gate).
- v13: turn 10 provider stall (688 ms over 14 waits) on a 32 KiB ring.
- v14: ring retry loop published `ctx->ring` after task creation; fixed in v15.
- v15: 10/10 lossless but turn 8 `TTS-PLAY: ms=1623 dma_ovf=2 dma_active=1` on an answer of
  1590.5 ms; root cause was the end-of-stream empty-ring wait described above, fixed in v16.

## 2026-12-27 long-answer playback increment: single streaming TTS request and segmented answer ring

Date: 2026-12-27 (later increment on top of `0b8191b`). Final image `yankivo.bin` 979456 B,
SHA-256 `B62ACD42486549EF44AFEAA58B54B13405F14D2F63F84C70C477578D60FDFEC6` (ESP-IDF v5.4.1
`-Werror` fresh build, host `ctest` 11/11 PASS). Software/device evidence only.

### Reported symptom and diagnosis

The exact long Turkish weather answer (559 characters) played with heavy stuttering, most
noticeably near the last sentence, but still reached the end. The answer was split into four
sentence/word pieces (`167, 162, 160, 67` characters), each a separate HTTP request with its own
WAV header. A local transparent TTS proxy and the computer microphone recording showed:

- Provider (Turkish Piper `speaches-ai/piper-tr_TR-dfki-medium`, voice `dfki`) **full 559-char
  request**: 38.9 s of audio (22.05 kHz mono PCM16) arrives in 3.8-4.9 s; first byte ~0.5-0.7 s;
  maximum inter-chunk gap 0.67-1.0 s while it streams faster than real time. A 3927-character
  test streamed 272 s of audio in 28.9 s (12.0 MB, max gap 0.95 s).
- **Piecewise requests**: each boundary waited for the provider's time-to-first-byte
  (0.5-2.4 s); per-piece totals were 9.4-10.5 s for 10.9-12.4 s pieces and 2.4 s for the
  4.35 s last piece. Device telemetry on the pre-fix image showed `feed_wait_ms=112..1154`
  (`feed_wait_n=3..6`) and `TTS-PLAY ms=40053` vs 38812 ms expected (+1241 ms, `dma_ovf=125`)
  in one direct run; proxy runs reached `feed_wait_ms=112` and `prime_ms=869`.
- **Ring size fragmentation**: even with one streaming request, heap fragmentation after
  STT/LLM/TLS sometimes left the largest free block at 40 KiB, so the contiguous stream buffer
  fell back to 32 KiB (~0.7 s of 22.05 kHz WAV) and a 508 ms provider pause drained it
  (`feed_wait_ms=508`, `dma_ovf=60`, +588 ms on a 38905 ms answer).

### Changes

- **Single streaming TTS request**: `ykv_tts_test_stream()` sends the complete input unchanged
  in one provider request and streams the WAV body incrementally (2 KiB reads) through the
  existing start/write callbacks; a transient failure before any PCM is forwarded is retried once
  (the started-stream failure path is preserved). The ~180-scalar sentence splitter was removed;
  `TTS_CHUNK_CHARS`/`tts_next_chunk()` are gone. The input is still bounded only by the request/heap
  budget and never rewritten for the provider.
- **Segmented answer ring**: the pipeline raw-WAV ring is now 4-24 independent 4 KiB malloc
  blocks (16-96 KiB) sized from current free heap with a 24 KiB reserve, instead of one contiguous
  `xStreamBuffer`. Send/receive walk blocks under a mutex with 1 ms wait slices; prime and
  telemetry semantics are unchanged. This restores a 57-74 KiB cushion (~1.3-1.7 s) even when the
  largest free block is only 7-14 KiB.
- Host tests updated for the single-request contract:
  `test_tts_stream_sends_whole_answer_in_one_request` and
  `test_tts_stream_keeps_started_stream_on_midstream_failure` (plus the existing retry,
  raw-input, write-failure and header tests). Host `ctest` 11/11 PASS.

### v18 physical long-answer runs (Turkish prompt via laptop speaker -> device STT -> mock LLM
returning the exact 559-char answer -> device TTS -> device speaker)

Harness `D:\yanviko-work\ykv-long-answer-test-20261227\long_answer_test.py`; the laptop prompt is
now a Turkish Piper rendering (`prompt-tr.wav`), the computer microphone records the room at
48 kHz in a separate process over the whole answer, and COM7 serial records device telemetry.

| Run | Mode | Answer ring | `TTS-PLAY ms` | Expected | Delta | `dma_ovf`/`dma_active` | `feed_wait_ms` |
|---|---|---:|---:|---:|---:|---|---:|
| `run-direct-1798362529066653600` | direct | 61440 | 39083 | 39090.8 | -7.8 | 0 / 0 | 20 |
| `run-direct-1798362584179690700` | direct | 73728 | 38983 | 38997.9 | -14.9 | 0 / 0 | 0 |
| `run-proxy-1798362638094064700` | proxy | 57344 | 39103 | 39114.0 | -11.0 | 0 / 0 | 0 |

All three reached `PIPE: done llm=200 tts=200`, played the full answer, and closed the follow-up
silently without speech. Room-microphone RMS gaps of 80-250 ms correspond to the Turkish Piper
voice's natural pauses between sentences/words; there is no gap cluster at former piece boundaries
(now a single request) and none at the last sentence. The computer microphone cannot establish
speech intelligibility or whether a gap is audible rather than a spoken pause; device telemetry is
the timing/counter authority.

Earlier pre-fix runs retained for comparison: `run-1798360783069567200` (proxy, 4 pieces,
`feed_wait_ms=0` but `prime_ms=134`, room mic produced 31.1 s because the recorder process was
hard-terminated mid-write — discarded), `run-proxy-1798360972797556800` (`feed_wait_ms=112`),
`run-direct-1798361054897050900`, `run-direct-1798361276953257200` (`dma_ovf=125`,
`feed_wait_ms=1154`, +1240.9 ms), `run-direct-1798361443967949300`, and the v17 runs
`run-direct-1798362131651198300` / `run-proxy-1798362187026814300` (single request but
contiguous ring; one later run `run-direct-1798362243178236700` fell back to 32 KiB and showed
`feed_wait_ms=508 dma_ovf=60`).

## Out-of-scope inspection note

`audio.c` retains two diagnostic-only manual `>>16` conversion excerpts (`read_long_block()` and
the H1 diagnostic/echo views around its former lines 797/897). They are outside the production
capture path (`audio_product_capture_pcm()` -> `audio_dsp_convert_slot_s32()`) and were reported,
not modified. No change was made to `audio_vad_*`, `audio_capture_ring_*`, `wake.c`, `wav.c`,
`audio_thinking.c`, wake flow, tone/playback, or the 6000 ms follow-up window.

## API and timing invariants retained

10 ms blocks remain 480 interleaved frames -> 160 output S16 samples / 320 bytes;
`written`, callback, `raw_block`, early `stop`, WAV header, STT byte count and
`silence_ms` are unchanged. The converter is initialized once per capture session;
its state is 288 bytes on ESP32. Host Unity tests pass 8/8 including DC/startup,
zero, slot discrimination, 480/481 continuity, clipping, invalid arguments and KISS
aliasing checks; `design_audio_dsp.py --check` passes.
