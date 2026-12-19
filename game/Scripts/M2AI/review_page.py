"""Build the local spectator review with synchronized angles and a squad inspector.
The generated page reads the neighbouring MP4s. It needs no server or network.
"""
from __future__ import annotations

import json
from pathlib import Path

if __package__:
    from .battle_film import EDIT
    from .battle_replay import ART,STEM,BattleReplay
else:
    from battle_film import EDIT
    from battle_replay import ART,STEM,BattleReplay

CHAPTERS=[
    (0,"双方接近","蓝2"),
    (34,"首次接敌","蓝2"),
    (46,"绕墙入掩","蓝1"),
    (56,"交替推进","蓝1"),
    (96,"到位接替","蓝1"),
    (129,"红军反击","红3"),
    (155,"单人救援","红1"),
    (225,"掩护撤退","蓝2"),
    (261,"沙袋后回击","蓝2"),
    (269,"前组脱离","蓝2"),
    (320,"红军后撤","红1"),
    (338,"终场态势","红2"),
]


def export_review(c):
    template=Path(__file__).with_name("battle_review.html").read_text(encoding="utf8")
    reasons=sorted({u["reason"] for f in c.frames for u in f["units"].values()})
    actions=sorted({u["action"] for f in c.frames for u in f["units"].values()})
    names=list(c.squads)
    ids=[uid for name in names for uid in c.squads[name]]
    marks=[]
    labels=dict(withdraw="下令后撤",assign="前往救援",secured="伤员安置",handoff="掩护换手",
                bound_start="开始移动",command="调整主攻",contact="发现目标",down="倒地",
                smoke="烟幕展开",release="恢复间距",cancel="撤销救援",drag_start="拖带转移",
                line_ready="进入掩体",aid_start="接触伤员",reform="重组掩护")
    for e in c.events:
        if e.kind not in labels:
            continue
        who=e.actor[:2]
        if e.kind in ("down","command"):
            who=e.target[:2]
        if e.kind=="command":
            desc=e.actor+" 选定 "+e.target
        elif e.kind=="withdraw":
            desc=e.detail
        elif e.kind=="bound_start":
            desc=e.target+" 组"+e.detail
        elif e.kind=="handoff":
            desc=e.detail
        elif e.kind=="down":
            desc=e.target+" 失去行动能力"
        elif e.kind=="contact":
            desc=e.actor+" 发现 "+e.target
        elif e.kind in ("smoke","line_ready","reform"):
            desc=e.detail
        else:
            desc=e.actor+" → "+e.target
        marks.append([e.tick,who,labels[e.kind],desc])
    featured={"wall":1,"redwall":4,"sand":3,"push":1,"aid":0,"aidteam":0,"aidend":0}
    data=dict(
        duel=[(0,"两军接近","蓝2",0),(34,"首次接触","红2",2),(53,"交替推进","红2",3),
              (71,"红军救援","红2",5),(89,"蓝军换手","蓝2",4),(125,"蓝军救援","蓝2",5),
              (184,"红军跟进","红2",4),(228,"下令后撤","蓝2",1),(248,"交火转移","红2",1),
              (266,"掩体回击","蓝2",3),(286,"红军遇袭","红2",2),(320,"第二次换手","蓝2",1)],
        cuts=[[x.start,x.tick,x.focus,featured.get(x.view,0)] for x in EDIT],
        chapters=CHAPTERS,
        ids=ids, names=names, reasons=reasons,actions=actions,events=marks,
        units=[[uid.split("-")[1],c.frames[0]["units"][uid]["group"]] for uid in ids[:6]],
        covers={k:spot.barrier.kind for k,spot in c.world.cover.items()},
        frames=[
            [[f["squads"][name][p] for p in ("phase","cohesion","ready","cover_count","reason")]
             +[[actions.index(u["action"]),reasons.index(u["reason"]),u["health"],round(u["stamina"]),
                u["pressure"],u["ammo"],u["cover"] or "",int(u["stationed"]),int(u["safe"])]
               for uid in c.squads[name] for u in (f["units"][uid],)] for name in names]
            for f in c.frames]
    )
    stream=json.dumps(data,separators=(",",":"),ensure_ascii=False).replace("<","\\u003c")
    page=template.replace("__DATA__",stream).replace("__STEM__",STEM)
    path=ART/f"{STEM}-review.html"
    path.write_text(page,encoding="utf8")
    return path


if __name__=="__main__":
    c=BattleReplay()
    c.verify(showcase=True)
    print(export_review(c))
