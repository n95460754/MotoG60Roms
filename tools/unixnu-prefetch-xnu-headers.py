#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fill UniXNU's prepare-xnu-source.py cache from git, for build hosts where api.github.com,
codeload.github.com and raw.githubusercontent.com are not reachable but `git fetch` is.

prepare-xnu-source.py restores public headers newer XNU omits (iokit/DriverKit, its crypto/ subfolder,
EXTERNAL_HEADERS/TrustCache) from earlier Apple tags. It lists them through the GitHub API (skipped when its
listing cache exists) and downloads each one with urllib from the listing's download_url, checking the git
blob hash. This writes the listing caches with file:// download URLs into a local copy fetched with git,
so the script runs unchanged and still verifies every header.

  unixnu-prefetch-xnu-headers.py TREE [--driverkit-tag xnu-12377.121.6] [--trustcache-tag xnu-8796.101.5]

TREE is the assembled UniXNU build tree (out/<device>/<os>/<config>/tree).
"""
import argparse
import hashlib
import json
import subprocess
import tempfile
from pathlib import Path

XNU = 'https://github.com/apple-oss-distributions/xnu.git'


def git(*args, cwd=None):
    return subprocess.run(['git', *args], cwd=cwd, check=True, capture_output=True).stdout


def blob_sha(data):
    return hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()


def headers(repo, tag, directory):
    """[(name, bytes)] of the .h files directly in `directory` at `tag`."""
    out = []
    listing = git('ls-tree', f'refs/tags/{tag}', f'{directory}/', cwd=repo).decode()
    for line in listing.splitlines():
        meta, path = line.split('\t', 1)
        if meta.split()[1] != 'blob' or not path.endswith('.h'):
            continue
        out.append((path.rsplit('/', 1)[1], git('show', f'refs/tags/{tag}:{path}', cwd=repo)))
    if not out:
        raise SystemExit(f'no headers in {tag}:{directory}')
    return out


def write(tree, repo, tag, directory, cache_name):
    entries = []
    store = tree / '.cache/sources/xnu-headers' / tag / directory
    store.mkdir(parents=True, exist_ok=True)
    for name, data in headers(repo, tag, directory):
        (store / name).write_bytes(data)
        entries.append({'type': 'file', 'name': name, 'sha': blob_sha(data),
                        'download_url': (store / name).as_uri()})
    cache = tree / '.cache/sources' / cache_name
    cache.parent.mkdir(parents=True, exist_ok=True)
    cache.write_text(json.dumps(entries) + '\n')
    print(f'{tag}:{directory}: {len(entries)} headers -> {cache.relative_to(tree)}')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('tree', type=Path)
    ap.add_argument('--driverkit-tag', default='xnu-12377.121.6')
    ap.add_argument('--trustcache-tag', default='xnu-8796.101.5')
    args = ap.parse_args()
    tree = args.tree.resolve()
    if not (tree / 'scripts/prepare-xnu-source.py').is_file():
        raise SystemExit(f'{tree}: not a UniXNU build tree (run "unixnu tree" first)')
    with tempfile.TemporaryDirectory() as tmp:
        repo = Path(tmp) / 'xnu'
        git('init', '-q', str(repo))
        for tag in {args.driverkit_tag, args.trustcache_tag}:
            git('fetch', '-q', '--depth', '1', '--filter=blob:none', XNU, f'refs/tags/{tag}:refs/tags/{tag}', cwd=repo)
        dk = args.driverkit_tag
        tc = args.trustcache_tag
        write(tree, repo, dk, 'iokit/DriverKit', f'xnu-driverkit-{dk.removeprefix("xnu-")}.json')
        write(tree, repo, dk, 'iokit/DriverKit/crypto', f'xnu-driverkit-crypto-{dk.removeprefix("xnu-")}.json')
        write(tree, repo, tc, 'EXTERNAL_HEADERS/TrustCache', f'xnu-trustcache-{tc.removeprefix("xnu-")}.json')


if __name__ == '__main__':
    main()
