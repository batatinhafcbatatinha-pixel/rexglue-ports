#!/usr/bin/env python3
"""settings_check: checks that the PC settings the launcher writes reach a running game port (games/<game>).

usage: python tools/settings_check.py games/<game> [--game-files DIR] [--seconds N] [--only NAME ...]

The ports read their [opcoes] ini next to the executable (the file named by "ini" in the game's launcher.json,
shared/src/pc_settings.cpp) and log what is in force once the window is up ("[pc] settings: ..."); with
PCS_FPS_LOG=1 they also log the frame rate every 5 s ("[pc] fps N"). For each case this writes the keys, starts
the built executable the way the game's tools/play.py does (plus the SDK's --log_file), stops it after a few seconds and checks that output.
A key the game does not offer (not in its launcher.json) skips the case. The ini is restored afterwards.
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

# name: ({ini key: value}, {field of the "[pc] settings" line: expected value}, extra checks)
# extra: a regex that must appear, or ('fps', lo, hi) on the highest "[pc] fps" report.
CASES = {
    'fps-60': ({'limite_fps': 60, 'vsync': 1}, {'fps': 60}, [('fps', 55, 62)]),
    'fps-30': ({'limite_fps': 30}, {'fps': 30}, [('fps', 27, 32)]),
    'fps-unlimited': ({'limite_fps': 0, 'vsync': 0}, {'vsync': 0}, []),
    'vsync-off': ({'vsync': 0}, {'vsync': 0}, []),
    'msaa-4': ({'msaa': 4}, {'msaa': 4}, []),
    'msaa-off': ({'msaa': 0}, {'msaa': 0}, []),
    'fxaa': ({'fxaa': 1}, {'fxaa': 1}, []),
    'fsr': ({'ampliacao': 1, 'resolucao': 2}, {'upscale': 1, 'resolution': 2}, []),
    'aniso-16': ({'anisotropico': 16}, {'aniso': 16}, []),
    'aspect': ({'proporcao': 1}, {'aspect': 1}, []),
    'borderless': ({'modo_tela': 1}, {'display': 1}, []),
    'vulkan': ({'api_grafica': 1}, {'api': 1}, [r'graphics API: Vulkan']),
}
SETTINGS = re.compile(r'\[pc\] settings: (.*)')


def write_ini(path, base, writes):
    lines = base.splitlines() if base else []
    if not any(l.strip().lower() == '[opcoes]' for l in lines):
        lines += ['[opcoes]']
    start = next(i for i, l in enumerate(lines) if l.strip().lower() == '[opcoes]')
    end = next((i for i in range(start + 1, len(lines)) if lines[i].strip().startswith('[')), len(lines))
    for key, value in writes.items():
        for i in range(start + 1, end):
            if re.match(rf'\s*{re.escape(key)}\s*=', lines[i], re.I):
                lines[i] = f'{key}={value}'
                break
        else:
            lines.insert(end, f'{key}={value}')
            end += 1
    path.write_text('\n'.join(lines) + '\n', encoding='utf-8')


def run(command, cwd, seconds):
    out = Path(cwd) / 'settings_check.log'
    env = dict(os.environ, PCS_FPS_LOG='1')
    for k in [k for k in env if k.startswith('PCS_') and k != 'PCS_FPS_LOG']:
        del env[k]
    runtime_log = Path(cwd) / 'settings_check.runtime.log'   # the SDK's own log (--log_file)
    runtime_log.unlink(missing_ok=True)
    with out.open('wb') as log:
        p = subprocess.Popen(command + ['--log_file=' + str(runtime_log)], cwd=cwd, env=env, stdout=log,
                             stderr=subprocess.STDOUT)
        try:
            p.wait(seconds)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
    text = out.read_text(encoding='utf-8', errors='replace')
    if runtime_log.is_file():
        text += runtime_log.read_text(encoding='utf-8', errors='replace')
        runtime_log.unlink()
    out.unlink()
    return text


def fields(line):
    got = {}
    for part in line.split(', '):
        m = re.match(r'(\w+) (-?\d+)$', part.strip())
        if m:
            got[m.group(1)] = int(m.group(2))
        m = re.match(r'(-?\d+) Hz$', part.strip())
        if m:
            got['hz'] = int(m.group(1))
    return got


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('game')
    ap.add_argument('--game-files')
    ap.add_argument('--seconds', type=float, default=45)
    ap.add_argument('--only', nargs='*')
    args = ap.parse_args()
    game = Path(args.game).resolve()
    launcher = json.loads((game / 'launcher.json').read_text(encoding='utf-8'))
    kit = json.loads((game / 'kit.json').read_text(encoding='utf-8'))
    offered = {it['key'] for g in launcher.get('groups', []) for it in g.get('items', [])}
    exe, ini = game / launcher['exe'], game / launcher['ini']
    files = Path(args.game_files).resolve() if args.game_files else (game / 'game_files').resolve()
    if not exe.is_file() or not files.is_dir():
        raise SystemExit('need the built executable and the game files')
    command = [str(exe), '--game_data_root=' + str(files)] + kit.get('play_args', [])
    original = ini.read_bytes() if ini.is_file() else None
    failed = 0
    try:
        for name, (writes, expect, extra) in CASES.items():
            if args.only and name not in args.only:
                continue
            if not set(writes) <= offered:
                print(f'skip {name}  (the game does not offer {sorted(set(writes) - offered)})')
                continue
            write_ini(ini, original.decode('utf-8', errors='replace') if original else '', writes)
            text = run(command, exe.parent, args.seconds)
            lines = SETTINGS.findall(text)
            got = fields(lines[0]) if lines else {}
            fps = [int(v) for v in re.findall(r'\[pc\] fps (\d+)', text)]
            missing = [] if lines else ['no "[pc] settings" line']
            missing += [f'{k}={got.get(k)} (want {v})' for k, v in expect.items() if lines and got.get(k) != v]
            for e in extra:
                if isinstance(e, tuple):
                    # the highest report: logos and pre-rendered videos run at their own rate
                    if not fps or not (e[1] <= max(fps) <= e[2]):
                        missing.append(f'fps {fps[-6:]} (want {e[1]}-{e[2]})')
                elif not re.search(e, text):
                    missing.append(e)
            print(f'{"ok  " if not missing else "FAIL"} {name}' + (f'  {missing}' if missing else ''))
            if lines:
                print('       ' + lines[0][:220])
            if fps:
                print('       fps: ' + ' '.join(map(str, fps[-12:])))
            failed += bool(missing)
            time.sleep(2)
    finally:
        if original is None:
            ini.unlink(missing_ok=True)
        else:
            ini.write_bytes(original)
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
