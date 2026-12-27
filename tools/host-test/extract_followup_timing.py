"""Extract a verbatim production capture block for host-only timing checks.

The generated source also asserts the one shared no-speech assignment, absence
of the removed per-followup getter, and ordering of real playback finish before
PIPELINE_DONE. This is a source-level regression check, not hardware acceptance.
"""
from pathlib import Path
import re
import sys


def fail(message):
    raise SystemExit(message)


def main():
    if len(sys.argv) != 3:
        fail("usage: extract_followup_timing.py portal_server.c output.h")
    source_path, output_path = map(Path, sys.argv[1:])
    text = source_path.read_text(encoding="utf-8")
    contracts = (
        "#define STT_RECORD_BYTES_PER_MS 32U\n"
        "#define STT_RECORD_LEVEL_FLOOR 130\n"
        "#define STT_RECORD_PEAK_LEVEL 1500\n"
        "#define STT_RECORD_END_LEVEL 90\n"
        "#define STT_RECORD_NOISE_START 60\n"
        "#define STT_RECORD_SPEECH_BLOCKS 5U\n"
        "#define STT_RECORD_WARMUP_MS 150U\n"
        "#define STT_RECORD_VOICED_MS 200U\n"
    )
    ring_contracts = (
        "#define STT_RECORD_RING_BYTES 40960U\n"
        "#define STT_RECORD_FOLLOWUP_PREROLL_BYTES (STT_RECORD_RING_BYTES - 4096U)\n"
    )
    for line in (contracts + ring_contracts).splitlines(keepends=True):
        if text.count(line) != 1:
            fail(f"production constant changed; update mirrored host stub: {line}")
    constant = "#define STT_RECORD_NO_SPEECH_MS 6000U"
    if len(re.findall(re.escape(constant), text)) != 1:
        fail("expected the single initial/follow-up 6000 ms contract")
    assignment = "ctx->no_speech_limit_ms = STT_RECORD_NO_SPEECH_MS;"
    if text.count(assignment) != 1:
        fail("capture must assign exactly the shared initial no-speech limit")
    if "ctx->no_speech_limit_ms = followup ?" in text:
        fail("capture must not select a separate follow-up timeout")
    if "ykv_llm_test_followup_ms" in text:
        fail("legacy per-turn timeout getter is still used")
    finish = text.index("finish_error = audio_playback_finish();")
    published = text.index("s_pipeline.state = PIPELINE_DONE;", finish)
    gate = text.index("if (run_pipeline && s_pipeline.state == PIPELINE_DONE", 0)
    if not gate < finish < published:
        fail("playback teardown must precede follow-up eligibility")
    # Pipeline playback now finishes inside its dedicated decode/playback task;
    # pipeline_run must join that task (pipeline_tts_finish) before publishing
    # PIPELINE_DONE.
    task_finish = text.index("ctx->finish_error = audio_playback_finish();")
    task_done = text.index("xSemaphoreGive(ctx->done);", task_finish)
    if task_done < task_finish:
        fail("pipeline playback task must release done after audio finish")
    join = text.index("pipeline_tts_finish(&decode, &finish_error", 0)
    if not join < published:
        fail("pipeline_run must join playback task before PIPELINE_DONE")

    start = text.index("/* Capture callback: runs once per 10 ms block")
    # The test's generated include is placed after the semaphores, ring and
    # timer prototypes. Keep only the function, guarded by its production macro.
    function_start = text.index("static bool stt_record_block(", start)
    opening = text.index("{", function_start)
    depth = 0
    for index in range(opening, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                end = index + 1
                break
    else:
        fail("unterminated production capture callback")
    body = text[start:end]
    if "ctx->followup ? ykv_llm_test_followup_ms" in body:
        fail("callback still branches on the removed per-turn setting")
    if "return true;" not in body or "STT_RECORD_SPEECH_BLOCKS" not in body:
        fail("extraction must contain the real production speech gate")

    def function_body(signature):
        fn_start = text.index(signature)
        brace = text.index("{", fn_start)
        fn_depth = 0
        for pos in range(brace, len(text)):
            if text[pos] == "{":
                fn_depth += 1
            elif text[pos] == "}":
                fn_depth -= 1
                if fn_depth == 0:
                    return text[fn_start:pos + 1]
        fail(f"unterminated production function: {signature}")

    trim = function_body("static size_t stt_ring_trim(")
    if "ring->used > keep" not in trim or "ring->tail" not in trim or "return discard;" not in trim:
        fail("pre-roll trim must discard oldest ring bytes and report them")
    net_body = function_body("static void stt_record_net(")
    wait_body = net_body[net_body.index("while (!ctx->done &&"):
                          net_body.index("/* A local no-speech/stop close")]
    if "ctx->followup && !ctx->speech" not in wait_body:
        fail("ring trim must only run while a follow-up waits for speech")
    if ("stt_ring_trim(&ctx->ring, keep)" not in wait_body or
            "STT_RECORD_FOLLOWUP_PREROLL_BYTES" not in wait_body or
            "ctx->ring.capacity" not in wait_body or
            "ctx->active_blocks" not in wait_body or
            "ctx->trimmed += (unsigned)trimmed" not in wait_body):
        fail("follow-up wait must use bounded pre-roll plus pending active blocks")
    output_path.write_text(
        "/* Generated verbatim from portal_server.c; HOST-UNIT only. */\n"
        + constant + "\n" + ring_contracts + body + "\n" + trim + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
