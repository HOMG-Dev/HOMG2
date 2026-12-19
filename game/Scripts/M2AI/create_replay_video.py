"""Render a continuous-space tactical replay to an MP4 video."""

from __future__ import annotations

import contextlib
import io
import random
import shutil
import subprocess
import tempfile
from pathlib import Path
from typing import Any

from PIL import Image, ImageDraw, ImageFont

from defilade_style_ai import WORLD_SCALE, Simulator, scale_pos


ROOT = Path(__file__).resolve().parents[3]
OUTPUT = ROOT / "artifacts" / "defilade-ai-replay-openmap-v2.mp4"
WIDTH, HEIGHT = 1280, 720
FPS = 12
SUBSTEPS = 6
TICKS = 60

BG = "#0c1212"
PANEL = "#131d1b"
PANEL_ALT = "#192421"
GRID = "#34413a"
TEXT = "#e8eee6"
MUTED = "#a0afa1"
BLUE = "#61a6ff"
RED = "#ff786e"
GOLD = "#e7bf68"
GREEN = "#90c993"
FONT_PATH = r"C:\Windows\Fonts\Noto Sans SC (TrueType).otf"
FONT_BOLD_PATH = r"C:\Windows\Fonts\Noto Sans SC Bold (TrueType).otf"

FONT_S = ImageFont.truetype(FONT_PATH, 15)
FONT_M = ImageFont.truetype(FONT_PATH, 18)
FONT_L = ImageFont.truetype(FONT_BOLD_PATH, 27)
FONT_TITLE = ImageFont.truetype(FONT_BOLD_PATH, 38)


def snapshot(sim: Simulator) -> dict[str, Any]:
    blue = [u for u in sim.soldiers.values() if u.team == "蓝" and u.active]
    red = [u for u in sim.soldiers.values() if u.team == "红" and u.active]
    separation = min(
        (sim.world.distance(a.pos, b.pos) for a in blue for b in red),
        default=0,
    )
    return {
        "tick": sim.world.tick,
        "minimum_separation_m": round(separation),
        "rain": sim.world.rain,
        "smoke": list(sim.world.smoke),
        "features": [
            {
                "name": feature.name,
                "pos": feature.pos,
                "radius": feature.radius,
                "cover": feature.tile.cover,
                "rough": feature.tile.rough,
                "rally": feature.tile.rally,
            }
            for feature in sim.world.cover_features
        ],
        "obstacles": [
            {"name": obstacle.name, "points": list(obstacle.points)}
            for obstacle in sim.world.obstacles
        ],
        "units": {
            unit_id: {
                "kind": unit.kind.value,
                "team": unit.team,
                "team": unit.team,
                "pos": unit.pos,
                "fire_team": unit.fire_team,
                "health": unit.health,
                "stamina": unit.stamina,
                "suppression": unit.suppression,
                "ammo": unit.ammo,
                "wounded": unit.wounded,
                "downed": unit.downed,
                "secured": unit.secured,
                "action": unit.current_action,
                "active": unit.active,
            }
            for unit_id, unit in sim.soldiers.items()
        },
        "squads": {
            name: {
                "team": squad.team,
                "phase": squad.phase,
                "order": squad.order.value,
                "objective": squad.objective,
                "rally": squad.rally_point,
                "cohesion": squad.cohesion,
                "moving_team": squad.moving_team,
                "route": list(squad.command_route),
                "members": [unit.unit_id for unit in squad.members],
            }
            for name, squad in sim.squads.items()
        },
    }


def world_to_screen(pos: tuple[float, float]) -> tuple[float, float]:
    """Map world meters onto the full open-battlefield camera view."""
    x, y = pos
    return (58 + x * 0.75 / WORLD_SCALE, 195 + y * 0.68 / WORLD_SCALE)


def label(draw: ImageDraw.ImageDraw, xy: tuple[float, float], text: str,
          font: ImageFont.FreeTypeFont = FONT_M, fill: str = TEXT,
          anchor: str | None = None) -> None:
    draw.text(xy, text, font=font, fill=fill, anchor=anchor)


def rounded(draw: ImageDraw.ImageDraw, box: tuple[int, int, int, int], fill: str, radius: int = 14) -> None:
    draw.rounded_rectangle(box, radius=radius, fill=fill)


def terrain_color(cover: int) -> str:
    return {0: "#354136", 1: "#405842", 2: "#536247", 3: "#60714f"}[cover]


def road(draw: ImageDraw.ImageDraw, points: list[tuple[float, float]]) -> None:
    projected = [world_to_screen(scale_pos(point)) for point in points]
    draw.line(projected, fill="#37413c", width=12, joint="curve")
    draw.line(projected, fill="#5b6256", width=7, joint="curve")
    draw.line(projected, fill="#6b6a58", width=2, joint="curve")


def draw_ruins(draw: ImageDraw.ImageDraw, obstacle: dict[str, Any]) -> None:
    points = [world_to_screen(point) for point in obstacle["points"]]
    shadow = [(x + 5, y + 7) for x, y in points]
    draw.polygon(shadow, fill="#161d19")
    draw.polygon(points, fill="#596057", outline="#939387")
    center = (sum(p[0] for p in points) / len(points), sum(p[1] for p in points) / len(points))
    draw.line((center[0] - 15, center[1] - 5, center[0] + 9, center[1] + 3), fill="#343c38", width=3)
    draw.line((center[0] - 4, center[1] - 16, center[0] + 3, center[1] + 12), fill="#73776a", width=2)


def draw_tree_cluster(draw: ImageDraw.ImageDraw, center: tuple[float, float], count: int = 5) -> None:
    cx, cy = center
    offsets = [(-17, 0), (0, -11), (17, -2), (-8, 11), (12, 12), (29, 9), (-27, 15)]
    for index, (dx, dy) in enumerate(offsets[:count]):
        x, y = cx + dx, cy + dy
        draw.ellipse((x - 14, y + 2, x + 14, y + 10), fill="#242e27")
        color = ("#647c54", "#6e8559", "#566f4e")[index % 3]
        draw.ellipse((x - 11, y - 12, x + 11, y + 7), fill=color, outline="#82916b")


def draw_cover_features(draw: ImageDraw.ImageDraw, state: dict[str, Any]) -> None:
    for feature in state["features"]:
        name = feature["name"]
        center = world_to_screen(feature["pos"])
        radius = feature["radius"]
        horizontal = radius * 0.63 * 0.75 / WORLD_SCALE
        vertical = radius * 0.26 * 0.68 / WORLD_SCALE
        fill = terrain_color(feature["cover"])
        draw.ellipse((center[0] - horizontal, center[1] - vertical,
                      center[0] + horizontal, center[1] + vertical), fill=fill)
        if "灌木" in name or "林缘" in name or "树篱" in name:
            draw_tree_cluster(draw, center, 5 if "林缘" in name else 4)
        elif "弹坑" in name or "瓦砾" in name:
            draw.ellipse((center[0] - 19, center[1] - 9, center[0] + 19, center[1] + 8), fill="#303830", outline="#8c8c76", width=2)
            draw.ellipse((center[0] - 9, center[1] - 4, center[0] + 8, center[1] + 4), fill="#252c27")
        elif "壕沟" in name:
            draw.line((center[0] - 35, center[1] + 5, center[0] + 36, center[1] - 5), fill="#303a31", width=12)
            draw.line((center[0] - 34, center[1] + 3, center[0] + 37, center[1] - 7), fill="#8a8c70", width=2)
            for dx in (-22, 0, 22):
                draw.line((center[0] + dx, center[1] - 5, center[0] + dx + 4, center[1] - 13), fill="#aa9c72", width=3)
        elif "墙" in name or "堤" in name or "沙袋" in name:
            draw.line((center[0] - 25, center[1], center[0] + 25, center[1] - 6), fill="#96917a", width=7)
            draw.line((center[0] - 24, center[1] + 3, center[0] + 26, center[1] - 3), fill="#55594b", width=3)
        elif "集结" in name or "阵地" in name:
            draw.ellipse((center[0] - 19, center[1] - 10, center[0] + 19, center[1] + 10), outline=GREEN, width=2)
        elif feature["rough"]:
            for dx, dy in ((-13, 0), (5, -7), (15, 3)):
                draw.ellipse((center[0] + dx - 6, center[1] + dy - 3,
                              center[0] + dx + 7, center[1] + dy + 4), fill="#777768")


def rounded_route(points: list[tuple[float, float]]) -> list[tuple[float, float]]:
    if len(points) < 3:
        return points
    output = [points[0]]
    for index in range(1, len(points) - 1):
        before, pivot, after = points[index - 1:index + 2]
        start = (pivot[0] * 0.68 + before[0] * 0.32, pivot[1] * 0.68 + before[1] * 0.32)
        end = (pivot[0] * 0.68 + after[0] * 0.32, pivot[1] * 0.68 + after[1] * 0.32)
        output.append(start)
        for step in range(1, 5):
            t = step / 5
            inverse = 1 - t
            output.append((inverse * inverse * start[0] + 2 * inverse * t * pivot[0] + t * t * end[0],
                           inverse * inverse * start[1] + 2 * inverse * t * pivot[1] + t * t * end[1]))
        output.append(end)
    output.append(points[-1])
    return output


def event_caption(event: Any) -> str:
    if event.kind == "environment":
        return event.detail
    if event.kind == "route_change":
        return "障碍或接触更新，指挥官重新规划路线"
    if event.kind == "team_swap":
        return f"{event.actor}交替职责，{event.detail}"
    if event.kind == "contact":
        return f"{event.actor}发现 {event.target}，共享接触情报"
    if event.kind == "intel_shared":
        return f"小队收到目标 {event.target} 的新鲜接触情报"
    if event.kind == "wound":
        return f"{event.target}负伤，生命与小队组织度下降"
    if event.kind == "down":
        return f"{event.target}倒地，指挥官安排救援"
    if event.kind == "drag":
        return f"{event.actor}拖带 {event.target} 进入掩体"
    if event.kind == "near_miss":
        return f"{event.target}受到压制，体力与组织度下降"
    if event.kind == "shot_missed":
        return "按旧接触位置射击，目标已经移动"
    return ""


def event_color(event: Any) -> str:
    if event.kind in {"wound", "down"}:
        return RED
    if event.kind == "drag":
        return GREEN
    if event.kind in {"route_change", "team_swap"}:
        return BLUE
    if event.kind == "environment":
        return GOLD
    if event.kind == "near_miss":
        return GOLD
    return MUTED


def draw_bar(draw: ImageDraw.ImageDraw, x: int, y: int, width: int, value: int, color: str) -> None:
    draw.rounded_rectangle((x, y, x + width, y + 7), radius=3, fill="#29332f")
    if value > 0:
        draw.rounded_rectangle((x, y, x + width * value // 100, y + 7), radius=3, fill=color)


def draw_frame(state: dict[str, Any], previous: dict[str, Any] | None, frame_index: int,
               events: list[Any]) -> Image.Image:
    image = Image.new("RGB", (WIDTH, HEIGHT), BG)
    draw = ImageDraw.Draw(image)
    tick = state["tick"]

    label(draw, (45, 27), "战术回放", FONT_TITLE)
    label(draw, (48, 78), "开放地图 3.2 × 1.44 km    ·    连续坐标    ·    原型模拟", FONT_M, MUTED)
    label(draw, (1235, 43), f"SIMULATION  /  {tick:02d} : {TICKS}", FONT_M, MUTED, "ra")
    draw.rectangle((45, 119, 1235, 121), fill="#28332e")
    draw.rectangle((45, 119, 45 + int(1190 * tick / 40), 121), fill=BLUE)

    # An overhead view of open continuous terrain. There are no visible cells,
    # movement lanes, platform outlines or board edges.
    rounded(draw, (40, 145, 844, 548), PANEL)
    label(draw, (60, 159), "开放战场俯视", FONT_L)
    label(draw, (815, 167), f"蓝方推进  →    最小间距 {state['minimum_separation_m']} m", FONT_S,
          RED if state["minimum_separation_m"] < 250 else MUTED, "ra")
    draw.rectangle((51, 188, 832, 512), fill="#334135")
    # Irregular clearings and vegetation bands give the terrain depth.
    field_bands = [
        ([(0, 15), (260, 10), (340, 100), (220, 170), (20, 150)], "#394b39"),
        ([(610, 5), (1000, 5), (1000, 135), (820, 175), (650, 125)], "#3c503a"),
        ([(0, 300), (180, 280), (330, 370), (285, 450), (0, 450)], "#39483a"),
        ([(650, 330), (830, 275), (1000, 320), (1000, 450), (670, 450)], "#3d4f3a"),
        ([(350, 4), (515, 8), (485, 60), (370, 80)], "#3c4637"),
    ]
    for polygon, color in field_bands:
        draw.polygon([world_to_screen(scale_pos(point)) for point in polygon], fill=color)

    # Roads and thin field tracks follow continuous world coordinates.
    road(draw, [(5, 250), (130, 260), (260, 243), (395, 251), (520, 240), (675, 254), (830, 240), (995, 245)])
    road(draw, [(220, 42), (252, 108), (310, 162), (395, 220)])
    road(draw, [(555, 270), (600, 323), (685, 382), (780, 432)])

    # Obstacle shadows, ruins and irregular cover patches.
    for obstacle in state["obstacles"]:
        draw_ruins(draw, obstacle)
    draw_cover_features(draw, state)

    # Fire lines show long-range engagements without implying a ballistic simulation.
    for event in events:
        if event.kind != "fire":
            continue
        shooter = state["units"].get(event.actor)
        target = state["units"].get(event.target)
        if shooter and target:
            draw.line((world_to_screen(shooter["pos"]), world_to_screen(event.position or target["pos"])),
                      fill="#e7bf6870", width=2)

    # Route through free space. It follows visible waypoints around obstacles.
    blue_squad = state["squads"]["蓝方"]
    route = blue_squad["route"]
    if len(route) > 1:
        projected_route = rounded_route([world_to_screen(point) for point in route])
        draw.line(projected_route, fill="#14212a", width=10, joint="curve")
        draw.line(projected_route, fill="#77baff", width=4, joint="curve")

    # Rally zone and objective marker.
    objective = world_to_screen(blue_squad["objective"])
    draw.ellipse((objective[0] - 15, objective[1] - 9, objective[0] + 15, objective[1] + 9), outline=GOLD, width=3)
    draw.line((objective[0] - 8, objective[1], objective[0] + 8, objective[1]), fill=GOLD, width=2)
    label(draw, (objective[0] + 16, objective[1] - 14), "目标", FONT_S, GOLD)
    rally = world_to_screen(blue_squad["rally"])
    draw.ellipse((rally[0] - 16, rally[1] - 9, rally[0] + 16, rally[1] + 9), outline=GREEN, width=2)
    label(draw, (rally[0] - 4, rally[1] + 13), "集结", FONT_S, GREEN, "mt")

    # Smoke and rain alter visibility.
    for smoke in state["smoke"]:
        center = world_to_screen(smoke)
        for dx, dy, radius in ((-13, 0, 18), (5, -6, 23), (20, 2, 17), (1, 7, 21)):
            draw.ellipse((center[0] + dx - radius, center[1] + dy - radius * 0.45,
                          center[0] + dx + radius, center[1] + dy + radius * 0.45), fill="#969e97")
        label(draw, center, "烟", FONT_S, "#27312d", "mm")
    if state["rain"]:
        rain_rng = random.Random(3100 + tick)
        for _ in range(55):
            x = rain_rng.randint(60, 825)
            y = rain_rng.randint(192, 502)
            length = rain_rng.randint(8, 15)
            draw.line((x, y, x - 5, y + length), fill="#8da6ae", width=1)

    # Continuous unit positions are interpolated between simulation steps.
    stacked: dict[tuple[int, int], int] = {}
    fraction = (frame_index % SUBSTEPS + 1) / SUBSTEPS
    for unit_id, unit in state["units"].items():
        if previous and unit_id in previous["units"]:
            old_x, old_y = previous["units"][unit_id]["pos"]
        else:
            old_x, old_y = unit["pos"]
        new_x, new_y = unit["pos"]
        x = old_x + (new_x - old_x) * fraction
        y = old_y + (new_y - old_y) * fraction
        group = (round(x / 38), round(y / 38))
        slot = stacked.get(group, 0)
        stacked[group] = slot + 1
        offset = [(-7, -7), (7, -6), (-5, 8), (8, 7), (0, -15), (0, 16)][slot % 6]
        cx, cy = world_to_screen((x, y))
        cx += offset[0]
        cy += offset[1]
        color = BLUE if unit["team"] == "蓝" else RED
        if unit["kind"] == "步兵":
            draw.ellipse((cx - 5, cy - 4, cx + 5, cy + 4), fill=color, outline="#f2f2e9", width=1)
        else:
            draw.polygon(((cx, cy - 7), (cx + 6, cy), (cx, cy + 6), (cx - 6, cy)), fill=color, outline="#f2f2e9")
            draw.line((cx - 3, cy - 2, cx + 3, cy - 2), fill="#18201d", width=1)
        label(draw, (cx, cy), unit_id[-1], FONT_S, "#ffffff", "mm")
        if unit["secured"]:
            draw.line((cx - 7, cy + 10, cx + 7, cy - 10), fill=GOLD, width=3)
        elif unit["wounded"]:
            label(draw, (cx + 12, cy - 10), "+", FONT_S, RED, "mm")
        elif unit["suppression"] >= 55:
            label(draw, (cx + 12, cy - 10), "!", FONT_S, GOLD, "mm")

    # Small legend and weather status.
    label(draw, (61, 523), f"天气  {'降雨' if state['rain'] else '干燥'}    可见烟雾  {len(state['smoke'])}    200m内按脱离接触处理", FONT_S, MUTED)
    draw.ellipse((420, 529, 436, 543), fill=BLUE)
    label(draw, (443, 523), "步兵", FONT_S)
    draw.polygon(((510, 536), (518, 528), (526, 536), (518, 544)), fill=RED)
    label(draw, (532, 523), "重型志愿兵", FONT_S)
    label(draw, (820, 523), "路线绕开实体障碍", FONT_S, MUTED, "ra")
    # A grounded 200 m scale marker makes the close-combat threshold legible.
    scale_x, scale_y = 748, 491
    scale_width = int(200 * 0.75 / WORLD_SCALE)
    draw.line((scale_x, scale_y, scale_x + scale_width, scale_y), fill=TEXT, width=3)
    draw.line((scale_x, scale_y - 4, scale_x, scale_y + 4), fill=TEXT, width=2)
    draw.line((scale_x + scale_width, scale_y - 4, scale_x + scale_width, scale_y + 4), fill=TEXT, width=2)
    label(draw, (scale_x + scale_width // 2, scale_y - 6), "200 m", FONT_S, TEXT, "ms")

    # Unit and squad conditions.
    rounded(draw, (862, 145, 1240, 548), PANEL_ALT)
    label(draw, (883, 159), "指挥与状态", FONT_L)
    label(draw, (1092, 167), "生命", FONT_S, RED, "mm")
    label(draw, (1165, 167), "体力", FONT_S, BLUE, "mm")
    row_y = 205
    for squad_name, team_color in (("蓝方", BLUE), ("红方", RED)):
        squad = state["squads"][squad_name]
        label(draw, (884, row_y), squad_name, FONT_M, team_color)
        label(draw, (1216, row_y), squad["phase"], FONT_S, TEXT, "ra")
        draw_bar(draw, 884, row_y + 23, 330, squad["cohesion"], team_color)
        label(draw, (884, row_y + 30), f"组织度  {squad['cohesion']}", FONT_S, MUTED)
        label(draw, (1216, row_y + 30), f"机动组 {squad['moving_team']}", FONT_S, MUTED, "ra")
        row_y += 51
        for member_id in squad["members"]:
            unit = state["units"][member_id]
            actions = {"移动": "机动", "观察": "观察", "射击": "射击", "压制射击": "压制", "掩体内恢复": "恢复", "进入掩体": "入掩", "受压": "受压", "拖带伤员": "拖带", "已救至掩体": "救回", "止血稳定": "止血", "换弹": "换弹"}
            status = "救回" if unit["secured"] else "倒地" if unit["downed"] else "负伤" if unit["wounded"] else actions.get(unit["action"], "待命")
            label(draw, (887, row_y), member_id.split("-", 1)[-1], FONT_S, TEXT)
            label(draw, (1000, row_y), status, FONT_S, RED if unit["wounded"] or unit["downed"] else MUTED)
            draw_bar(draw, 1064, row_y + 6, 62, unit["health"], RED if unit["health"] < 70 else GREEN)
            draw_bar(draw, 1135, row_y + 6, 62, unit["stamina"], GOLD if unit["stamina"] < 30 else BLUE)
            row_y += 22
        row_y += 5

    # Event captions explain what changed this simulation step.
    rounded(draw, (40, 565, 1240, 684), PANEL)
    label(draw, (60, 580), "本步事件", FONT_M, TEXT)
    useful = [event for event in events if event_caption(event)]
    if useful:
        priority = {"drag": 0, "down": 1, "wound": 2, "route_change": 3, "environment": 3,
                    "team_swap": 4, "near_miss": 5, "contact": 6, "intel_shared": 7}
        ranked = sorted(useful, key=lambda event: priority.get(event.kind, 8))
        main_caption = event_caption(ranked[0])
        secondary = "   ·   ".join(event_caption(event) for event in ranked[1:3])
        accent = event_color(ranked[0])
    else:
        main_caption = "两组沿连续地形机动，接敌后再更新动作"
        secondary = ""
        accent = MUTED
    label(draw, (190, 580), main_caption, FONT_M, accent)
    if secondary:
        label(draw, (190, 613), secondary, FONT_S, MUTED)
    label(draw, (1217, 655), "射程与战斗结果均为原型假设，不代表游戏实机参数", FONT_S, MUTED, "ra")

    if tick == 0:
        rounded(draw, (0, 0, WIDTH, HEIGHT), BG, 0)
        label(draw, (WIDTH // 2, 250), "开放战场小队 AI", FONT_TITLE, TEXT, "mm")
        label(draw, (WIDTH // 2, 315), "公里级开放战场  ·  掩体机动  ·  伤员救援", FONT_L, BLUE, "mm")
        label(draw, (WIDTH // 2, 390), "步兵 + 重型志愿兵   /   固定种子 6", FONT_M, MUTED, "mm")
        label(draw, (WIDTH // 2, 475), "概念推演画面，不是 Defilade 游戏录像", FONT_S, MUTED, "mm")
    return image


def main() -> None:
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise SystemExit("ffmpeg is required to encode the replay")

    sim = Simulator(seed=6, verbose=False)
    frames: list[tuple[dict[str, Any], dict[str, Any] | None, list[Any]]] = []
    previous = snapshot(sim)
    frames.append((previous, None, []))
    for _ in range(TICKS):
        event_start = len(sim.events)
        with contextlib.redirect_stdout(io.StringIO()):
            sim.step()
        current = snapshot(sim)
        tick_events = [event for event in sim.events[event_start:] if event.tick == current["tick"]]
        frames.append((current, previous, tick_events))
        previous = current

    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="defilade-replay-") as temp_dir:
        frame_dir = Path(temp_dir)
        frame_index = 0
        for _ in range(FPS * 2):
            draw_frame(frames[0][0], None, frame_index, []) \
                .save(frame_dir / f"frame_{frame_index:05d}.png")
            frame_index += 1
        for state, prior, events in frames[1:]:
            for _ in range(SUBSTEPS):
                draw_frame(state, prior, frame_index, events) \
                    .save(frame_dir / f"frame_{frame_index:05d}.png")
                frame_index += 1
        last_state = frames[-1][0]
        last_events = frames[-1][2]
        for _ in range(FPS * 3):
            draw_frame(last_state, None, frame_index, last_events) \
                .save(frame_dir / f"frame_{frame_index:05d}.png")
            frame_index += 1
        command = [
            ffmpeg, "-y", "-loglevel", "error", "-framerate", str(FPS),
            "-i", str(frame_dir / "frame_%05d.png"),
            "-c:v", "libx264", "-preset", "medium", "-crf", "20",
            "-pix_fmt", "yuv420p", "-movflags", "+faststart",
            "-metadata", "title=Open-terrain squad AI prototype replay",
            "-metadata", "comment=Continuous-space concept simulation, seed 6, meter scale, 200 m close-combat threshold",
            str(OUTPUT),
        ]
        subprocess.run(command, check=True)

    print(OUTPUT)
    print(f"frames={frame_index}, fps={FPS}, duration_seconds={frame_index / FPS:.1f}, bytes={OUTPUT.stat().st_size}")


if __name__ == "__main__":
    main()
