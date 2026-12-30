"""Optional offline regression test of unchanged catalog profiles against RC1 build 13."""
from pathlib import Path
import json
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BASE = "7f35eee081411cee6759a1bb8ad7aee0c1af7fcd"
RATES = (44100, 48000, 88200, 96000)
CHUNK = 32 * 256 * 2 * 4  # 32 stereo float blocks, after priming


def compile_test(headers, binary):
    subprocess.run(["c++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-I", headers, ROOT / "tests/catalog_signal.cpp", "-o", binary], check=True)


def compare(temp):
    for name in ("Ring.h", "DSP.h", "Resampler.h", "LiveProtocol.h", "EQTypes.h"):
        (temp / name).write_bytes(subprocess.check_output(
            ["git", "show", f"{BASE}:src/audio/{name}"], cwd=ROOT))
    compile_test(temp, temp / "old")
    compile_test(ROOT / "src/audio", temp / "new")
    catalog = json.loads((ROOT / "src/app/Resources/Catalog.json").read_bytes())
    if not catalog:
        raise SystemExit("Empty catalog")
    commands = temp / "profiles.txt"
    with commands.open("w") as output:
        for profile in catalog:
            bands = profile["bands"]
            print("config", 1, profile["preamp"], len(bands),
                  *(int(b[k]) if k == "enabled" else b[k] for b in bands
                    for k in ("type", "hz", "db", "q", "enabled", "channel")), file=output)

    def run(binary):
        with commands.open("rb") as source:
            return subprocess.Popen([temp / binary], stdin=source, stdout=subprocess.PIPE)

    with run("old") as old, run("new") as new:
        for profile in catalog:
            for rate in RATES:
                before, after = old.stdout.read(CHUNK), new.stdout.read(CHUNK)
                if len(before) != CHUNK or len(after) != CHUNK:
                    raise SystemExit(f"Missing output for {profile['name']} at {rate} Hz")
                if before != after:
                    offset = next(i for i in range(CHUNK) if before[i] != after[i])
                    raise SystemExit(f"Mismatch for {profile['name']} at {rate} Hz, frame {offset // 8}")
        for process in (old, new):
            if process.stdout.read(1) or process.wait() != 0:
                raise SystemExit("Unexpected PCM length or render failure")
    print(f"PASS {len(catalog)} profiles × {len(RATES)} rates, "
          f"{len(catalog)*len(RATES)*CHUNK//8} identical stereo frames against {BASE[:7]}")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        compare(Path(directory))
