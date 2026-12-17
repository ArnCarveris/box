import csv
from collections import defaultdict
from io import TextIOWrapper
from math import ceil, isfinite
from pathlib import Path
from statistics import mean
import sys
import tarfile


def number(value):
    return f'{value:.4f}'


def stages(row):
    return {label: float(value) for label, value in
            (item.rsplit('=', 1) for item in row['labels'].split('|') if item)}


def summarize(host, name, phase, rows):
    revision, scene, trial = name.split('-')
    record = dict(host=host, revision=revision, scene=scene, trial=trial,
                  phase=phase, frames=len(rows))
    for key in ['wall', 'main', 'render', 'gpu']:
        times = [float(row[key]) for row in rows]
        if not all(isfinite(t) and t >= 0 for t in times):
            raise ValueError((name, phase, key))
        worst = rows[times.index(max(times))]
        times.sort()
        for stat, value in [('mean', mean(times)), ('p95', times[ceil(.95 * len(times)) - 1]),
                            ('p99', times[ceil(.99 * len(times)) - 1]), ('max', times[-1])]:
            record[f'{key}_{stat}'] = number(value)
        record[f'{key}_late'] = sum(t > 8.3 for t in times)
        record[f'{key}_frame'] = worst['frame']
        ordered = sorted(stages(worst).items(), key=lambda pair: -pair[1])
        record[f'{key}_passes'] = '|'.join(f'{k}={number(v)}' for k, v in ordered[:3])
    for key in ['span', 'wait', 'passes', 'pending', 'bytes', 'queued', 'readbacks', 'scratch',
                'oldest', 'cpu_pending', 'query_pending', 'query_bytes']:
        record[f'{key}_max'] = max(float(r[key]) for r in rows) if key in rows[0] else ''
    for key in ['terrain_ms', 'record_ms', 'edits', 'resolves', 'samples', 'cells', 'lanes',
                'dispatches', 'pages', 'requests', 'superseded', 'modifiers_ms', 'biome_ms',
                'tiles_ms', 'query_ms', 'cached', 'height_bytes']:
        record[f'{key}_mean'] = number(mean(float(r[key]) for r in rows)) if key in rows[0] else ''
    labels = [stages(row) for row in rows]
    for key in ['texture graphs', 'terrain stack', 'terrain pins', 'terrain palette',
                'terrain weights', 'terrain deficit', 'forward', 'grass', 'terrain cache']:
        record[key] = number(mean(p.get(key, 0) for p in labels))
    return record


def records(archive):
    with tarfile.open(archive, 'r:*') as traces:
        for member in traces:
            if not member.name.endswith('.csv'):
                continue
            path = Path(member.name)
            groups = defaultdict(list)
            last = -1
            with TextIOWrapper(traces.extractfile(member), encoding='utf8') as stream:
                for row in csv.DictReader(stream):
                    frame = int(row['frame'])
                    if frame <= last or int(row['passes']) <= 0 or float(row['wall']) <= 0:
                        raise ValueError((member.name, frame))
                    groups[row['phase']].append(row)
                    last = frame
            if not groups:
                raise ValueError(member.name)
            for phase, rows in groups.items():
                yield summarize(path.parent.name, path.stem, phase, rows)


def main():
    writer = None
    for path in sys.argv[1:]:
        for row in records(path):
            if not writer:
                writer = csv.DictWriter(sys.stdout, row.keys(), lineterminator='\n')
                writer.writeheader()
            writer.writerow(row)


if __name__ == '__main__':
    main()
