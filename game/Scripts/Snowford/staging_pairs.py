"""Compare the same confirmed casualties, not just two different totals."""

import argparse
from collections import Counter
from html import escape
import json
from pathlib import Path


LABELS = {"lost": "仅旧版", "missed": "都未读到", "gained": "仅新版", "both": "两版均读到"}
PAYLOADS = {"rifle": "步枪", "rpg": "火箭弹", "frag": "破片雷"}


def readings(row):
    result = {}
    for event in row["results"]:
        for person in event["fallen"]:
            key = (round(event["t"], 4), event["source"], person)
            if key in result:
                raise ValueError(f"同一次倒地重复登记：{key}")
            result[key] = (event["payload"], person in event["seen"])
    if len(result) != row["fallen"] or sum(seen for _, seen in result.values()) != row["seen"]:
        raise ValueError("逐人读数与单局汇总不一致")
    return result


def compare(before, after):
    if before["name"] != after.get("reference") or not after.get("combat"):
        raise ValueError("先用 --reference 做战斗对照，不能只按种子配对")
    for row in (before, after):
        if row["shadow"] or row["failures"] or not row["battle"]["closed"]:
            raise ValueError("仅比较通过审计且正常结束的实播")
    for field in ("seed", "layout", "initial", "kits", "map", "width", "height", "seconds", "fps", "finish"):
        if before["battle"][field] != after["battle"][field]:
            raise ValueError(f"两份审计的 {field} 不同")
    if before["mode"] != after["baseline_mode"]:
        raise ValueError("对照版本开关不一致")
    old, new = readings(before), readings(after)
    total = after["combat"].get("down", 0)
    if len(old.keys() | new.keys()) > total:
        raise ValueError("两版记录的不同倒地人次超出战斗记录，须检查身份和时钟")
    changes = []
    for key in sorted(old.keys() & new.keys()):
        at, source, person = key
        payload, earlier = old[key]
        weapon, later = new[key]
        if payload != weapon:
            raise ValueError(f"同一受击者的武器记录不同：{key}")
        state = ("both" if later else "lost") if earlier else ("gained" if later else "missed")
        changes.append(dict(t=at, source=source, person=person, payload=payload, state=state))
    return dict(seed=int(after["battle"]["seed"]), layout=after["battle"]["layout"], total=total,
                common=len(changes), unmatched=total-len(changes), changes=changes)


def jump(folder, row, title, stamp=0.):
    page = folder / (row["name"] + ".html")
    if not page.is_file():
        return escape(title) + "（无图）"
    anchor = f"#t={max(0., stamp-1.25):.4f}" if stamp else ""
    return f'<a href="{page.resolve().as_uri()}{anchor}">{escape(title)}</a>'


def render(before, after, pair, base, current):
    def links(stamp):
        return jump(base, before, "旧版", stamp) + "　" + jump(current, after, "新版", stamp)

    def value(key):
        return f'{before[key]} → {after[key]}'

    states = Counter(change["state"] for change in pair["changes"])
    old = states["both"] + states["lost"]
    new = states["both"] + states["gained"]
    name = f'{pair["seed"]}'
    if pair["layout"]:
        name = f'阵型 {pair["layout"]} · ' + name
    cells = [name, links(0.), value("takes"), value("near_still"), value("mixed_moves"), value("recovery"),
             value("lost"), f'{old} → {new} / {pair["common"]}', pair["unmatched"]]
    row = "<tr>" + "".join(f"<td>{cell}</td>" for cell in cells) + "</tr>"
    items = []
    for change in pair["changes"]:
        state = change["state"]
        at = change["t"]
        payload = escape(PAYLOADS.get(change["payload"], change["payload"]))
        item = (f'<tr><td>{name}</td><td>{at:.3f} s</td><td>{payload}</td>'
                f'<td>{change["source"]} → {change["person"]}</td><td class="{state}">{LABELS[state]}</td>'
                f'<td>{links(at)}</td></tr>')
        items.append((state, item))
    return row, items


def publish(baseline, current, folder):
    def load_report(path):
        return json.loads((path / "staging.json").read_text(encoding="utf-8"))

    originals = load_report(baseline)
    previous = {row["name"]: row for row in originals}
    updated = load_report(current)
    if not updated or len(previous) != len(originals) or len(updated) != len(previous):
        raise ValueError("对照组不齐或含重复日志")
    pairs, games, choices = [], [], []
    for after in sorted(updated, key=lambda row: (row["battle"]["layout"], row["battle"]["seed"])):
        before = previous.pop(after.get("reference"), None)
        if before is None:
            raise ValueError(f'缺少对应的旧版，或同一旧版重复使用：{after["name"]}')
        pair = compare(before, after)
        game, changes = render(before, after, pair, baseline, current)
        pairs.append(dict(pair, before=before["name"], after=after["name"]))
        games.append(game)
        choices.extend(changes)
    states = Counter(state for state, _ in choices)
    unmatched = sum(item["unmatched"] for item in pairs)
    counts = "　".join(f"{title} {states[key]}" for key, title in LABELS.items())
    title = f"{len(pairs)} 局　共同结算 {len(choices)} 人次　{counts}　未配对 {unmatched}"
    template = Path(__file__).with_name("staging_pairs.html").read_text(encoding="utf-8")
    items = "".join(line for key in LABELS for state, line in choices if state == key)
    page = template.replace("__TITLE__", title).replace("__GAMES__", "".join(games)).replace("__ITEMS__", items)
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "index.html").write_text(page, encoding="utf-8")
    (folder / "pairs.json").write_text(json.dumps(pairs, ensure_ascii=False, indent=2), encoding="utf-8")
    print(title)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path, help="旧版审计目录")
    parser.add_argument("current", type=Path, help="经 --reference 核对的新版审计目录")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    publish(args.baseline, args.current, args.out)
