"""Check every pinned download in games/*/kit.json and tools/x360port/sdk.json.

A pin must still be downloadable, and a GitHub release asset must not come from a nightly tag (nightlies are
deleted after a while, which breaks the build on a fresh machine). For release assets the SHA-256 in the pin is
compared with the digest GitHub reports, so nothing large is downloaded.

    python tools/check_pins.py        (GITHUB_TOKEN, when set, raises the API rate limit)
"""
import json
import os
from pathlib import Path
import re
import sys
import urllib.error
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
RELEASE = re.compile(r'^https://github\.com/([^/]+)/([^/]+)/releases/download/([^/]+)/([^/]+)$')


def pins(node, where):
    if isinstance(node, dict):
        if isinstance(node.get('url'), str):
            yield where, node
        for key, value in node.items():
            yield from pins(value, f'{where}.{key}')
    elif isinstance(node, list):
        for index, value in enumerate(node):
            yield from pins(value, f'{where}[{index}]')


def request(url, api=False):
    headers = {'User-Agent': 'rexglue-ports-check-pins'}
    token = os.environ.get('GITHUB_TOKEN')
    if api:
        headers['Accept'] = 'application/vnd.github+json'
        if token:
            headers['Authorization'] = 'Bearer ' + token
    return urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=60)


releases = {}


def check(pin):
    url, sha = pin['url'], pin.get('sha256')
    match = RELEASE.match(url)
    if not match:
        with request(url):
            return None
    owner, repo, tag, name = match.groups()
    if tag.startswith('nightly'):
        return f'nightly tag {tag} (nightlies get deleted; pin a stable release)'
    key = (owner, repo, tag)
    if key not in releases:
        with request(f'https://api.github.com/repos/{owner}/{repo}/releases/tags/{tag}', api=True) as r:
            releases[key] = {a['name']: a for a in json.load(r)['assets']}
    asset = releases[key].get(name)
    if asset is None:
        return f'release {owner}/{repo} {tag} has no asset {name}'
    digest = asset.get('digest') or ''
    if sha and digest.startswith('sha256:') and digest[7:] != sha:
        return f'sha256 {sha} but GitHub reports {digest[7:]}'
    return None


def main():
    files = sorted(ROOT.glob('games/*/kit.json')) + [ROOT / 'tools/x360port/sdk.json']
    failures = 0
    for path in files:
        data = json.loads(path.read_text(encoding='utf-8'))
        for where, pin in pins(data, path.relative_to(ROOT).as_posix()):
            try:
                problem = check(pin)
            except urllib.error.HTTPError as error:
                problem = f'HTTP {error.code}'
            except OSError as error:
                problem = str(error)
            print(('FAIL ' if problem else 'ok   ') + where + ': ' + pin['url'] + (f' -> {problem}' if problem else ''))
            failures += bool(problem)
    if failures:
        print(f'{failures} pinned download(s) need updating (url and sha256)', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
