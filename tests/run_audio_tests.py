#!/usr/bin/env python3
"""Sanitize the shared mixer and real Pico A2DP state machine with SDK codecs."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument("--pico-sdk", type=Path, default=Path(".build-tools/pico-sdk"))
parser.add_argument("--cc", default=os.environ.get("CC", "cc"))
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
bt = args.pico_sdk.resolve() / "lib/btstack"
compiler = shlex.split(args.cc)
flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-g"]
env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0", UBSAN_OPTIONS="halt_on_error=1")


def run(argv):
    subprocess.run(argv, cwd=root, env=env, check=True)


with tempfile.TemporaryDirectory(prefix="pipsp-audio-") as directory:
    temp = Path(directory)
    mixer = temp / "mixer"
    run(compiler + flags + ["-Ishared", "shared/gateway_audio.c", "tests/gateway_audio_test.c", "-o", str(mixer)])
    run([str(mixer)])
    trampoline = temp / "trampoline"
    run(compiler + flags + ["tests/audio_trampoline_test.c", "-o", str(trampoline)])
    run([str(trampoline)])
    # Compile the actual USB resume entry point with the kernel audio tests.
    # The remaining USB driver needs Sony hardware; keep its resume body intact.
    usb_source = (root / "remotejoy-minus/remotejoy_minus.c").read_text()
    resume = usb_source[usb_source.index("int rjmUsbResume(void)"):usb_source.index("int rjmUsbWaitForConnect(void)")]
    (temp / "usb_resume.inc").write_text(resume)
    suspend = usb_source[usb_source.index("int rjmUsbSuspend(void)"):usb_source.index("int rjmUsbResume(void)")]
    (temp / "usb_suspend.inc").write_text(suspend)
    app_source = (root / "psp/gateway_config_app/main.c").read_text()
    tone_source = app_source[app_source.index("static SceUID tone_thread"):app_source.index("static void play_tone(void)")]
    (temp / "test_tone.inc").write_text(tone_source)
    tone = temp / "test-tone"
    run(compiler + flags + ["-I" + str(temp), "tests/gateway_tone_test.c", "-o", str(tone)])
    run([str(tone)])
    psp_hooks = temp / "psp-hooks"
    run(compiler + flags + ["-Itests/psp_audio_stubs", "-Ishared", "-I" + str(temp), "-Wno-int-to-pointer-cast",
        "tests/gateway_psp_audio_test.c", "shared/gateway_audio.c", "-o", str(psp_hooks)])
    run([str(psp_hooks)])
    includes = [root / "tests/audio_stubs", root / "remotejoy-minus/pico2w", root / "shared",
                root / "remotejoy-minus/pico2w/external/joypad-os/src", bt / "src",
                bt / "3rd-party/yxml", bt / "3rd-party/bluedroid/encoder/include",
                bt / "3rd-party/bluedroid/decoder/include"]
    hostfs = temp / "hostfs"
    hostfs_flags = flags + ["-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-DBTSTACK_USE_CYW43=1"]
    hostfs_flags += ["-I" + str(path) for path in includes]
    hostfs_flags.append("-I" + str(root / "remotejoy-minus/rp2040-zero"))
    run(compiler + hostfs_flags + ["tests/gateway_hostfs_test.c", "shared/gateway_audio.c", "-o", str(hostfs)])
    run([str(hostfs)])
    backend_flags = flags + ["-ffunction-sections", "-fdata-sections", "-DBTSTACK_USE_CYW43=1"]
    backend_flags += ["-I" + str(path) for path in includes]
    sources = [root / "tests/gateway_audio_backend_test.c", root / "shared/gateway_audio.c",
               bt / "src/btstack_util.c", bt / "src/classic/btstack_sbc_bluedroid.c",
               bt / "src/classic/btstack_sbc_encoder_bluedroid.c", bt / "src/classic/btstack_sbc_plc.c"]
    sources += sorted((bt / "3rd-party/bluedroid/encoder/srce").glob("*.c"))
    sources += sorted((bt / "3rd-party/bluedroid/decoder/srce").glob("*.c"))
    objects = []
    for index, source in enumerate(sources):
        obj = temp / f"source-{index}.o"
        # SDK fixed-point arithmetic expects two's-complement signed wrapping.
        # Keep repository application code under the full overflow sanitizer.
        codec_flags = ["-fwrapv"] if "bluedroid" in str(source) else []
        run(compiler + backend_flags + codec_flags + ["-c", str(source), "-o", str(obj)])
        objects.append(str(obj))
    backend = temp / "backend"
    run(compiler + flags + ["-Wl,--gc-sections"] + objects + ["-lm", "-o", str(backend)])
    run([str(backend)])
