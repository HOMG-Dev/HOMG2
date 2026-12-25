"""Generate the Snowford frame capture arguments or check the saved log and CSV."""
import csv
from pathlib import Path
import re
from statistics import mean, median, quantiles
import sys

MODES = (0, 3, 2, 1, 2, 0, 1, 3, 1, 2, 3, 0)
INTERVAL = 680
# None means the setting and its priority must match the beginning of the run.
OVERRIDES = {
    "r.AntiAliasingMethod": (None, "2", "2", "2"),
    "r.Shadow.Virtual.SMRT.RayCountDirectional": (None, "4", "4", "4"),
    "r.DynamicGlobalIlluminationMethod": (None, None, "0", "0"),
    "r.ReflectionMethod": (None, None, "2", "2"),
    "r.Lumen.ScreenProbeGather.DownsampleFactor": (None, "32", None, None),
}


def capture_args(name):
    commands = []
    for index, mode in enumerate(MODES):
        start = INTERVAL * index
        commands.append(f"{start+1}:SnowfordFast {mode}")
        commands.extend(f"{start+5}:{key}" for key in OVERRIDES)
    print("-csvExecCmds=" + ",".join(commands))
    print("-ExecCmds=t.MaxFPS,r.VSync,r.ScreenPercentage,r.Nanite.Streaming.StreamingPoolSize,"
          f"csvprofile STARTFILE={name}.csv,csvprofile FRAMES={INTERVAL*len(MODES)}")


def compare(log_path):
    log = log_path.read_text(encoding="utf-8-sig", errors="replace")
    if re.search(r"-UseFixedTimeStep\b|-FPS=|-benchmark\b", log, re.I):
        raise ValueError("Use a real-time capture to measure frame rate")
    if "Capture Ended" not in log or re.search(
        r"Fatal error:|Ensure condition failed|Video memory has been exhausted|pool overflow", log, re.I
    ):
        raise ValueError("Check the render log for an incomplete capture or memory pressure")
    # Check both enable and restore. A missed console command would corrupt the comparison.
    if "SnowLight bind buildings=" not in log or log.count("SnowLight submit") < MODES.count(3):
        raise ValueError("Missing hybrid lighting data or activation. Include -CombatTrace.")
    for key, values in OVERRIDES.items():
        samples = re.findall(re.escape(key) + r' = "([^"]+)"\s+LastSetBy: (\w+)', log)
        if len(samples) != len(MODES) or samples != [
            samples[0] if values[m] is None else (values[m], "Temp") for m in MODES
        ]:
            raise ValueError(f"Unexpected overrides for {key}: {samples}")

    profile = Path(__file__).resolve().parents[2] / "Saved/Profiling/CSV" / (log_path.stem + ".csv")
    with profile.open(encoding="utf-8-sig", newline="") as stream:
        rows = list(csv.reader(stream))
    # UE adds counters during capture and repeats the complete header before the metadata.
    header = rows[-2]
    frames = rows[1:-2]
    if len(frames) != INTERVAL * len(MODES) or header[:len(rows[0])] != rows[0]:
        raise ValueError("Missing frame intervals or CSV columns")
    ft, gpu, local, visible, pool = map(header.index, (
        "FrameTime", "GPUTime", "GPUMem/LocalUsedMB",
        "NaniteStreamingDetail/VisibleStreamingDataSizeMB", "NaniteStreamingDetail/StreamingPoolSizeMB",
    ))
    print(f"{profile.name}  visible peak {max(float(r[visible]) for r in frames):.3f} MiB"
          f" / {max(float(r[pool]) for r in frames):.0f} MiB")
    lighting = header.index("GPU/SnowfordRoomBounce")
    print("mode        frames     fps   frame P95 ms   GPU median ms   local median MiB   room ms")
    for mode, name in enumerate(("Original", "Lumen", "Direct", "Hybrid")):
        # Skip warmup, history resets and the command boundary in each interval.
        sample = [r for i, m in enumerate(MODES) if m == mode
                  for r in frames[i*INTERVAL+180:(i+1)*INTERVAL-5]]
        times = [float(r[ft]) for r in sample]
        bounce = [float(r[lighting]) if lighting < len(r) and r[lighting] else 0 for r in sample]
        if (mode == 3 and median(bounce) <= 0) or (mode != 3 and any(bounce)):
            raise ValueError(f"Unexpected room lighting GPU pass in {name}")
        print(f"{name:10} {len(times):7d} {1000/mean(times):7.2f}"
              f" {quantiles(times, n=100)[94]:14.2f} {median(float(r[gpu]) for r in sample):15.2f}"
              f" {median(float(r[local]) for r in sample):18.1f} {median(bounce):9.4f}")


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--capture-args":
        capture_args(sys.argv[2])
    elif len(sys.argv) < 2 or sys.argv[1].startswith("--"):
        raise SystemExit("Usage: check_render.py --capture-args NAME | <capture.log> [...]")
    else:
        for name in sys.argv[1:]:
            compare(Path(name))
