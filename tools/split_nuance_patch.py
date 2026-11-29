"""Regenerate the Nuance patch from nuance-build and split it into upstream PRs.

usage: python -I tools/split_nuance_patch.py <clean NuanceResurrection-0.6.7 dir>

Writes nuance-patch/nuance-vlm2.diff (everything, for building nuance-live) and
nuance-patch/upstream/<pr>/<pr>.diff, each against stock 0.6.7 and applicable on its
own (git apply). Hunks are assigned by file; NuanceMain.cpp is split per hunk
(live-audio hunks vs the analog-stick hunk).
"""
import os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, 'nuance-build')
OUT = os.path.join(ROOT, 'nuance-patch')

PRS = {
    '01-pixel-store-y-saturation': ['src/ExecuteMEM.cpp'],
    '02-dma-flags-stride': ['src/video.cpp'],
    '03-analog-stick': ['src/InputManager.cpp', 'src/InputManager.h', 'src/Bios.h', 'src/NuanceMain.cpp'],
    '04-live-audio': ['src/NuanceMain.cpp', 'src/NuonEnvironment.cpp', 'Nuance.vcxproj', 'CMakeLists.txt',
                      'src/liveaudio.cpp', 'src/liveaudio.h'],
}
ORDER = ['src/ExecuteMEM.cpp', 'src/video.cpp', 'src/InputManager.cpp', 'src/InputManager.h', 'src/Bios.h',
         'src/NuanceMain.cpp', 'src/NuonEnvironment.cpp', 'src/liveaudio.cpp', 'src/liveaudio.h',
         'Nuance.vcxproj', 'CMakeLists.txt']


def file_diff(stock, rel):
    a = os.path.join(stock, rel)
    b = os.path.join(BUILD, rel)
    args = ['git', 'diff', '--no-index', '--no-color', '-U3',
            a if os.path.exists(a) else os.devnull, b]
    r = subprocess.run(args, capture_output=True)
    text = r.stdout.decode('utf-8', 'surrogateescape')   # keep CRs: CRLF sources need them
    if not text:
        return None
    lines = text.split('\n')
    # header: keep from '---' on, relabel paths
    i = next(k for k, l in enumerate(lines) if l.startswith('--- '))
    new = not os.path.exists(a)
    head = ['--- /dev/null' if new else '--- a/' + rel, '+++ b/' + rel]
    hunks, cur = [], None
    for l in lines[i + 2:]:
        if l.startswith('@@'):
            cur = [l]
            hunks.append(cur)
        elif cur is not None and l != '':
            cur.append(l)
    return head, hunks, new


def is_live(hunk):
    return any('liveaudio' in l.lower() for l in hunk if l[:1] in '+-')


def main():
    stock = sys.argv[1]
    parts = {}
    for rel in ORDER:
        d = file_diff(stock, rel)
        if d:
            parts[rel] = d
    def render(sel):
        out = []
        for rel in ORDER:
            if rel not in parts:
                continue
            head, hunks, new = parts[rel]
            hs = [h for h in hunks if sel(rel, h)]
            if hs:
                out += head
                for h in hs:
                    out += h
        return '\n'.join(out) + '\n'
    open(os.path.join(OUT, 'nuance-vlm2.diff'), 'w', newline='', encoding='utf-8', errors='surrogateescape').write(render(lambda r, h: True))
    for pr, files in PRS.items():
        def sel(rel, h, files=files, pr=pr):
            if rel not in files:
                return False
            if rel == 'src/NuanceMain.cpp':
                return is_live(h) == (pr == '04-live-audio')
            return True
        d = os.path.join(OUT, 'upstream', pr)
        os.makedirs(d, exist_ok=True)
        open(os.path.join(d, pr + '.diff'), 'w', newline='', encoding='utf-8', errors='surrogateescape').write(render(sel))
        print(pr, sum(1 for rel in files if rel in parts), 'files')


if __name__ == '__main__':
    main()
