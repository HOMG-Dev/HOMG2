"""Verify the rendered Snowford destruction test, including the actual hall light count."""
from pathlib import Path
import re
import sys


def verify(path):
    text = path.read_text(encoding="utf-8-sig", errors="replace")
    if not re.search(r"fracture_test cases=[1-9]\d* failures=0\b", text) or re.search(
        r"Fatal error:|Ensure condition failed|fracture_test failed|Shader compilation failed", text
    ):
        raise ValueError("The rendered fracture test did not pass")
    bind = re.search(r"SnowLight bind buildings=(\d+) lights=(\d+) samples=(\d+)", text)
    if not bind or int(bind[1]) < 2 or int(bind[2]) != 12 or int(bind[3]) == 0:
        raise ValueError("Expected the baked cottage and hall data and twelve authored lights")

    # Access points also appear for tree felling and collapse. Only a through-hole adds daylight.
    events = re.findall(r"masonry SM_House_00_L1 step=(\d)|SnowLight breach kit=(\d+) level=(\d+)"
                        r"|SnowLight submit openings=(\d+) down=(\d+) hallVisible=(\d+)", text)
    steps = []
    cottage = hall = collapsed = restored = False
    for step, kit, level, holes, down, visible in events:
        if step:
            steps.append(step)
        if kit == "0":
            if steps != ["1", "2", "3"] or level != "1" or cottage:
                raise ValueError("Cottage daylight must change exactly once, after the third hit")
            cottage = True
        if kit == "12":
            hall = True
        if down == "1":
            if not hall or holes != "0" or visible != "0":
                raise ValueError("Collapsed hall still has indoor lighting")
            collapsed = True
        if collapsed and (holes, down, visible) == ("0", "0", "12"):
            restored = True
    if not (cottage and hall and collapsed and restored):
        raise ValueError("Missing breach, collapse, or reset evidence")
    print(f"Room lighting OK: {bind[1]} buildings, cottage and hall breached, hall lights 12 -> 0 -> 12")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("Usage: check_room_lighting.py <rendered-fracture-test.log>")
    verify(Path(sys.argv[1]))
