#!/usr/bin/env python3
"""Remove only generated outputs; validate the complete plan before deleting."""
import argparse
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SUFFIXES = {'.o', '.elf', '.prx', '.map', '.dis'}


def plan(root, pico_build, tracked):
    paths = set()

    def add(path):
        path = Path(path)
        if not path.is_absolute():
            path = root / path
        if '..' in path.parts or not path.is_relative_to(root) or path == root:
            raise ValueError(f'Unsafe cleanup path: {path}')
        relative = path.relative_to(root)
        if relative.parts[0] in {'.git', '.build-tools', 'artifacts'}:
            raise ValueError(f'Protected cleanup path: {path}')
        if any(p.is_symlink() for p in [path, *path.parents] if p.is_relative_to(root)):
            raise ValueError(f'Symlink in cleanup path: {path}')
        if not path.exists():
            return
        if any((p == relative or p.is_relative_to(relative)) and
               not ('__pycache__' in p.parts and p.suffix == '.pyc') for p in tracked):
            raise ValueError(f'Cleanup would remove tracked source: {path}')
        paths.add(path)

    add(root / '.build')
    # PSP SDK outputs, including remnants of retired experimental applications.
    for directory in [root / 'remotejoy-minus', root / 'pspkit-usbnet/psp',
                      root / 'pspkit-usbnet/tests/netup']:
        for p in directory.glob('*'):
            if p.is_file() and (p.suffix in SUFFIXES or p.name in {'exports.c', 'EBOOT.PBP', 'PARAM.SFO'}):
                if p.relative_to(root) not in tracked:
                    add(p)
    for base in [root / 'psp', root / 'tests', root / 'scripts']:
        for p in base.rglob('*'):
            if p.name == '__pycache__' or (base.name == 'psp' and p.is_file() and
                    (p.suffix in SUFFIXES or p.name in {'exports.c', 'EBOOT.PBP', 'PARAM.SFO'})):
                if p.relative_to(root) not in tracked:
                    add(p)
    sources = [root / 'remotejoy-minus/pico2w', root / 'remotejoy-minus/rp2040-zero']
    custom = Path(pico_build)
    if not custom.is_absolute():
        custom = root / custom
    candidates = {custom}
    for source in sources:
        candidates.update(p for p in source.glob('build*') if p.is_dir())
    for p in candidates:
        # Validate custom paths even when they do not exist.
        add(p)
        if not p.exists() or p.is_relative_to(root / '.build'):
            continue
        # Standard output paths may contain an interrupted configure with no cache.
        if p.parent in sources and p.name in {'build', 'build-gateway'}:
            continue
        cache = p / 'CMakeCache.txt'
        expected = {f'CMAKE_HOME_DIRECTORY:INTERNAL={source}' for source in sources}
        if not cache.is_file() or not expected.intersection(cache.read_text().splitlines()):
            raise ValueError(f'Not a recognized Pico CMake build directory: {p}')
    return sorted(p for p in paths if not any(parent in paths for parent in p.parents))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pico-build', default='remotejoy-minus/pico2w/build-gateway')
    parser.add_argument('--dry-run', action='store_true')
    args = parser.parse_args()
    try:
        tracked = set()
        if (ROOT / '.git').exists():
            result = subprocess.run(['git', 'ls-files', '-z'], cwd=ROOT,
                                    check=True, capture_output=True)
            tracked = {Path(p) for p in result.stdout.decode().split('\0') if p}
        paths = plan(ROOT, args.pico_build, tracked)
        for p in paths:
            print(('Would remove ' if args.dry_run else 'Removing ') + str(p.relative_to(ROOT)))
            if not args.dry_run:
                if p.is_dir():
                    shutil.rmtree(p)
                else:
                    p.unlink()
        print(f'{len(paths)} generated paths ' + ('selected.' if args.dry_run else 'removed.'))
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f'Cleanup stopped: {error}\n')


if __name__ == '__main__':
    main()
