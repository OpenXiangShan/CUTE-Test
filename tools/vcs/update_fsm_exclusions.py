#!/usr/bin/env python3
"""Export, review and regenerate module-level URG FSM transition exclusions."""

import argparse
from collections import defaultdict, namedtuple
import gzip
import hashlib
import re
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
import xml.etree.ElementTree as ET


ROOT = Path(__file__).resolve().parents[2]
POLICY = ROOT / 'src/vcs/policy'
DUMP = 'fullexclude_module.fsm'
EL = 'fsm_exclusions.el'
MANIFEST = 'fsm_exclusions.sha256'

# Keys are Module, Module/Fsm and Module/Fsm/signature, respectively. Keep the
# URG transition spelling separate from its signature (e.g. 'h2->'h1 vs 2->1).
Catalog = namedtuple('Catalog', 'modules fsms transitions')


def read_catalog(path, dump):
    """Read a commented URG module dump or the active rules of a policy EL."""
    catalog = Catalog({}, {}, {})
    checksum = module = fsm = None
    for number, raw in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        line = raw.strip()
        if line.startswith('//'):
            if not dump:
                continue
            line = line[2:].strip()
            # The usage header also contains Fsm and Transition syntax examples.
            if not catalog.modules and checksum is None and not line.startswith('CHECKSUM:'):
                continue
            if not line.startswith(('CHECKSUM:', 'MODULE:', 'INSTANCE:', 'Fsm ', 'Transition ')):
                continue
        if not line:
            continue
        where = '{}:{}'.format(path, number)
        if line.startswith('INSTANCE:'):
            raise ValueError('{}: expected the module dump {}'.format(where, DUMP))
        match = re.fullmatch(r'CHECKSUM: "([0-9]+ [0-9]+)"', line)
        if match and checksum is None:
            checksum = match[1]
            module = fsm = None
            continue
        match = re.fullmatch(r'MODULE: ([A-Za-z0-9_]+)', line)
        if match and checksum and match[1] not in catalog.modules:
            module = match[1]
            catalog.modules[module] = checksum
            checksum = None
            continue
        match = re.fullmatch(r'Fsm ([A-Za-z0-9_$]+) "([0-9]+)"', line)
        if match and module:
            fsm = module + '/' + match[1]
            if fsm not in catalog.fsms:
                catalog.fsms[fsm] = match[2]
                continue
        match = re.fullmatch(r'Transition (\S+->\S+) "([0-9]+->[0-9]+)"', line)
        if match and fsm:
            key = fsm + '/' + match[2]
            if key not in catalog.transitions:
                catalog.transitions[key] = match[1]
                continue
        raise ValueError('{}: unexpected or duplicate rule: {}'.format(where, line))
    if checksum or not catalog.transitions:
        raise ValueError('{}: incomplete or empty FSM rules'.format(path))
    return catalog


def check_vdb(cov, catalog):
    """Catch stale dumps even when the module names and edge counts survived."""
    db = cov / 'template.vdb/snps/coverage/db'
    with gzip.open(str(db / 'design/verilog.design.xml')) as src:
        modules = {m.get('name'): m.get('chksum') for m in ET.parse(src).iter('srcdef')}
    with gzip.open(str(db / 'shape/fsm.verilog.shape.xml')) as src:
        shape = ET.parse(src)
    expected = Catalog({}, {}, {})
    for definition in shape.iter('fsmdef'):
        module = definition.attrib['name']
        expected.modules[module] = '{} {}'.format(modules[module], definition.attrib['chksum'])
        for fsm in definition.iter('fsmfsm'):
            name = module + '/' + fsm.attrib['name']
            expected.fsms[name] = fsm.attrib['chksum']
            states = {s.attrib['id']: s.attrib for s in fsm.iter('state')}
            for edge in fsm.iter('transition'):
                pair = [states[edge.attrib[attr]] for attr in ('fromid', 'toid')]
                signature = '->'.join(s['value'] for s in pair)
                expected.transitions[name + '/' + signature] = '->'.join(s['name'] for s in pair)
    for field, actual, wanted in zip(Catalog._fields, catalog, expected):
        for key in sorted(actual.keys() | wanted.keys()):
            if actual.get(key) != wanted.get(key):
                raise ValueError('{} and template.vdb disagree on {} ({}); re-export from current runs'
                                 .format(DUMP, key, field))


def rtl_hashes(cov, modules):
    hashes = {}
    for name in modules:
        source = cov.parent / 'rtl' / (name + '.sv')
        staged = cov / 'rtl' / source.name
        raw = source.read_bytes()
        # Reproduce compile_vcs.cmake's transformation using the very same filter.
        filtered = subprocess.check_output(
            ['awk', '-f', str(POLICY / 'exclude_nonsynth_coverage.awk')], input=raw)
        if filtered != staged.read_bytes():
            raise ValueError('{} differs from the staged RTL; rerun coverage'.format(source))
        hashes[name] = hashlib.sha256(raw).hexdigest()
    return hashes


def read_hits(report, catalog):
    """Only the module summary contributes; instance tables repeat these edges."""
    hits = {}
    for path in report.glob('mod*.html'):
        text = path.read_text(encoding='utf-8')
        table = text.partition('FSM Coverage for Module :')[2].partition('</div>')[0]
        if not table:
            continue
        module = re.search(r'<a [^>]*>([^<]+)</a>', table)
        if not module:
            raise ValueError('{}: missing module name'.format(path))
        for block in table.split('Summary for FSM :: ')[1:]:
            name = module[1] + '/' + block.partition('<')[0]
            for label, line, status in re.findall(
                    r'<td nowrap>([^<]+->[^<]+)</td>\s*<td class="rt">(\d+)</td>\s*'
                    r'<td>(Covered|Not&nbsp;Covered)</td>', block):
                if (name, label) in hits:
                    raise ValueError('{}: duplicate module transition {} {}'.format(path, name, label))
                hits[name, label] = ('covered' if status == 'Covered' else 'missed', line)
    expected = {(key.rsplit('/', 1)[0], label): key for key, label in catalog.transitions.items()}
    if hits.keys() != expected.keys():
        raise ValueError('{}: module transitions do not match {}; export a fresh FSM report'
                         .format(report, DUMP))
    return {key: hits[pair] for pair, key in expected.items()}


def show_diff(old, current, hits):
    print('Baseline: {} modules, {} FSMs, {} transitions'.format(*map(len, old)))
    print('Current:  {} modules, {} FSMs, {} transitions'.format(*map(len, current)))
    for field, before, after in zip(Catalog._fields, old, current):
        for sign, keys in [('-', before.keys() - after.keys()), ('+', after.keys() - before.keys())]:
            groups = defaultdict(list)
            for key in sorted(keys):
                if field == 'transitions':
                    fsm, signature = key.rsplit('/', 1)
                    groups[fsm].append(signature)
                else:
                    print('{} {}: {}'.format(sign, field, key))
            for name, values in groups.items():
                print('{} {}: {} {}'.format(sign, field, name, ', '.join(values)))
        for key in sorted(before.keys() & after.keys()):
            if before[key] != after[key]:
                print('~ {}: {}: {} => {}'.format(field, key, before[key], after[key]))
    removed = old.fsms.keys() - current.fsms.keys()
    added = current.fsms.keys() - old.fsms.keys()
    for name in sorted(removed):
        matches = [key for key in added if current.fsms[key] == old.fsms[name]]
        if len(matches) == 1 and sum(old.fsms[k] == old.fsms[name] for k in removed) == 1:
            print('? Same FSM checksum: {} => {} (verify manually)'.format(name, matches[0]))
    missed = sorted(key for key, (status, _) in hits.items() if status == 'missed')
    print('Missed module transitions: {}/{} (no automatic exclusions)'.format(len(missed), len(hits)))
    for key in missed:
        print('  {}  rtl/{}.sv:{}'.format(key, key.split('/')[0], hits[key][1]))


def checklist(catalog, hashes, hits):
    yield '# Mark [x] and append a reason after | only for reviewed exclusions.'
    yield '# Leave all other lines unchanged. Line numbers refer to the coverage build rtl/.'
    last_module = last_fsm = None
    for key in sorted(catalog.transitions):
        fsm = key.rsplit('/', 1)[0]
        module = fsm.split('/')[0]
        if module != last_module:
            yield ''
            yield '# {}.sv  SHA256 {}  CHECKSUM {}'.format(module, hashes[module], catalog.modules[module])
            last_module = module
        if fsm != last_fsm:
            yield '# {}  FSM checksum {}'.format(fsm, catalog.fsms[fsm])
            last_fsm = fsm
        status, line = hits[key]
        yield '[ ] {:<44} {:<7} L{:<6} |'.format(key, status, line)


def read_decisions(path, expected):
    lines = path.read_text(encoding='utf-8').splitlines()
    if len(lines) != len(expected):
        raise ValueError('{}: incomplete or stale checklist; regenerate with diff --write-review'.format(path))
    selected = {}
    for number, (line, original) in enumerate(zip(lines, expected), 1):
        if line.rstrip() == original:
            continue
        prefix, _, reason = line.partition('|')
        if not original.startswith('[ ]') or prefix + '|' != '[x]' + original[3:]:
            raise ValueError('{}:{}: stale or edited checklist; only change [ ] to [x] and add a reason'
                             .format(path, number))
        if not reason.strip():
            raise ValueError('{}:{}: missing exclusion reason'.format(path, number))
        selected[prefix.split()[1]] = reason.strip()
    if not selected:
        raise ValueError('{}: no reviewed exclusions selected'.format(path))
    return selected


def generate(out, catalog, hashes, selected):
    lines = ['// Reviewed module-level FSM transition exclusions. See fsm_exclusions.sha256.']
    modules = set()
    last_fsm = None
    for key, reason in sorted(selected.items()):
        module, name, signature = key.split('/')
        fsm = module + '/' + name
        if module not in modules:
            modules.add(module)
            lines.extend(['', 'CHECKSUM: "{}"'.format(catalog.modules[module]), 'MODULE: ' + module])
        if last_fsm != fsm:
            lines.append('Fsm {} "{}"'.format(name, catalog.fsms[fsm]))
            last_fsm = fsm
        lines.append('// ' + reason)
        lines.append('Transition {} "{}"'.format(catalog.transitions[key], signature))
    manifest = ''.join('{}  {}.sv\n'.format(hashes[m], m) for m in sorted(modules))
    out.mkdir(parents=True, exist_ok=True)
    for filename in (EL, MANIFEST):
        if (out / filename).is_dir():
            raise ValueError('{} is a directory'.format(out / filename))
    with TemporaryDirectory(dir=str(out)) as directory:
        tmp = Path(directory)
        (tmp / EL).write_text('\n'.join(lines) + '\n', encoding='utf-8')
        (tmp / MANIFEST).write_text(manifest, encoding='utf-8')
        for filename in (EL, MANIFEST):
            (tmp / filename).replace(out / filename)
    print('Wrote {} reviewed transitions in {} modules to {}'.format(len(selected), len(modules), out))


def export(cov, directory):
    vdbs = sorted(str(p) for p in cov.glob('runs/*/test.vdb') if p.is_dir())
    if not vdbs:
        raise ValueError('no runs/*/test.vdb under {}; run coverage first'.format(cov))
    if directory.exists() and any(directory.iterdir()):
        raise ValueError('{} is not empty; use a fresh --review-dir'.format(directory))
    directory.mkdir(parents=True, exist_ok=True)
    subprocess.run(['urg', '-dir', *vdbs, '-hier', str(POLICY / 'cute_coverage.hier'),
                    '-metric', 'fsm', '-dump', 'full_exclusions', 'fsm', '-report', 'report'],
                   cwd=str(directory), check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command')
    dump = commands.add_parser('export', help='run URG in an empty review directory')
    diff = commands.add_parser('diff', help='compare with the existing EL or a previous module dump')
    gen = commands.add_parser('generate', help='render only the checked transitions and SHA-256 manifest')
    for cmd in (dump, diff, gen):
        cmd.add_argument('--coverage-dir', type=Path, default=ROOT / 'build/vcs-coverage',
                         help='VCS coverage build (default: build/vcs-coverage)')
        cmd.add_argument('--review-dir', type=Path, help='URG export (default: COVERAGE_DIR/fsm-review)')
    for cmd in (diff, gen):
        cmd.add_argument('--review-file', type=Path, help='checklist (default: REVIEW_DIR/review.txt)')
    diff.add_argument('--baseline', type=Path, default=POLICY / EL, help='previous .el or full .fsm dump')
    diff.add_argument('--write-review', action='store_true', help='create a new, unchecked review file')
    gen.add_argument('--output-dir', type=Path, help='destination (default: REVIEW_DIR/candidate)')
    args = parser.parse_args()
    if not args.command:
        parser.error('select export, diff or generate')
    cov = args.coverage_dir.resolve()
    directory = args.review_dir or cov / 'fsm-review'
    if args.command == 'export':
        export(cov, directory)
    current = read_catalog(directory / DUMP, dump=True)
    try:
        check_vdb(cov, current)
    except KeyError as error:
        raise ValueError('template.vdb: missing FSM metadata: {}'.format(error)) from error
    hashes = rtl_hashes(cov, current.modules)
    hits = read_hits(directory / 'report', current)
    if args.command == 'export':
        print('Exported {} module transitions to {}'.format(len(hits), directory))
        return
    review = args.review_file or directory / 'review.txt'
    rows = list(checklist(current, hashes, hits))
    if args.command == 'diff':
        old = read_catalog(args.baseline, dump=args.baseline.suffix == '.fsm')
        print('Comparing against {} (only listed rules are compared)'.format(args.baseline))
        show_diff(old, current, hits)
        if args.write_review:
            with review.open('x', encoding='utf-8') as dst:
                dst.write('\n'.join(rows) + '\n')
            print('Review checklist: {}'.format(review))
    else:
        decisions = read_decisions(review, rows)
        generate(args.output_dir or directory / 'candidate', current, hashes, decisions)


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, EOFError, ET.ParseError, subprocess.CalledProcessError) as error:
        sys.exit('error: {}'.format(error))
