import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import subprocess
from tempfile import NamedTemporaryFile


root = Path(__file__).resolve().parents[2]
scenes = root / 'etc/scenes/pcg-medieval'
series = {
    'registered': [8, 16, 32, 64],
    'density': [1, 2, 3, 4, 5, 8, 15, 16, 17, 31, 32, 33, 64],
    'overlap': range(1, 17),
    'points': [16, 64, 256],
}


@contextmanager
def variant(key, count):
    name = 'paths' if key == 'points' else 'city'
    scene = (scenes / f'bench-{name}.flecs').read_text()
    run = (scenes / f'run-{name}.flecs').read_text()
    if key == 'points':
        old = 'fn path_count() -> i32 { 64 }'
        if scene.count(old) != 1:
            raise ValueError(old)
        scene = scene.replace(old, old.replace('64', str(count)))
    else:
        defaults = dict(registered=64, density=0, overlap=1)
        values = {**defaults, key: count}
        if key == 'overlap':
            values['density'] = 4
            if count == 16:
                marker = '    if i >= 288 {'
                if run.count(marker) != 1:
                    raise ValueError(marker)
                move = '    if i == 288 { ground.junction15[Position].x = 256 }'
                run = run.replace(marker, move + '\n' + marker)
        for field, default in defaults.items():
            old = f'const {field} = {default}'
            if scene.count(old) != 1:
                raise ValueError(old)
            scene = scene.replace(old, f'const {field} = {values[field]}')
    options = dict(mode='w', dir=scenes, suffix='.flecs')
    with NamedTemporaryFile(**options) as fixture, NamedTemporaryFile(**options) as script:
        fixture.write(scene)
        fixture.flush()
        script.write(run.replace(f'include bench-{name}', f'include {Path(fixture.name).stem}'))
        script.flush()
        yield Path(script.name).relative_to(root)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('binary', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('series', choices=series)
    parser.add_argument('values', nargs='*', type=int)
    parser.add_argument('--trials', type=int, default=3)
    args = parser.parse_args()
    counts = args.values or series[args.series]
    if args.trials < 1 or any(n not in series[args.series] for n in counts):
        parser.error('Invalid trial count or series value')
    args.output.mkdir(parents=True, exist_ok=True)
    missed = False
    for trial in range(1, args.trials + 1):
        for count in counts:
            out = args.output.resolve() / f'{args.series}{count}-{trial}'
            trace = out.with_suffix('.csv')
            with variant(args.series, count) as script, out.with_suffix('.log').open('x') as log:
                result = subprocess.run(
                    [args.binary.resolve(), '--headless', '--async-loads', script],
                    cwd=root, env=dict(os.environ, BOX_TERRAIN_TRACE=str(trace)),
                    stdout=log, stderr=subprocess.STDOUT)
            if result.returncode not in (0, 2) or not trace.stat().st_size:
                raise SystemExit(f'Invalid run at {out}')
            missed |= result.returncode == 2
            print(out.name, result.returncode, flush=True)
    return 2 if missed else 0


if __name__ == '__main__':
    raise SystemExit(main())
