from pathlib import Path
from base64 import b64encode
root = Path(__file__).resolve().parent
html = (root / 'viewer.html').read_text(encoding='utf-8')
for seed in (1337, 1338):
    path = f'../m2-e0/evidence/m2-e0-full-battle-seed-{seed}.mp4'
    video = (root / path).read_bytes()
    if video[4:8] != b'ftyp' or html.count(path) != 1:
        raise ValueError(f'Invalid video or link for {seed}')
    html = html.replace(path, 'data:video/mp4;base64,' + b64encode(video).decode('ascii'))
out = root.parents[1] / 'game/Saved/HOMG2-Review-84.html'
out.parent.mkdir(exist_ok=True, parents=True)
out.write_text(html, encoding='utf-8')
print(out)
