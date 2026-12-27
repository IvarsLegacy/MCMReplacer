"""Checks translation files of the shared format (Skyrim-Slot\\Gemeinsame-Uebersetzung.md): English -> translation,
<LANG>.json (flat object) or <LANG>.txt (English<TAB>translation, UTF-8 or UTF-16 with BOM, \\n = line break).

  python -I check_translations.py <file or folder> [...]

Reports, per entry:
  - a placeholder {0} {n} {he} ... that the translation lost or added (order may change)
  - %d %s %.1f ... and {} not the same and in the same order (printf/fmt: a wrong order crashes or garbles)
  - a gender choice {male|female} that is missing, added or not exactly two parts
Keys starting with _ are control keys (_name, _by, comments) and are skipped. Exit code 1 if anything was found."""
import json
import re
import sys
from collections import Counter
from pathlib import Path

NAMED = re.compile(r'\{[^{}|:][^{}|]*\}')          # {0} {n} {he} {name}
EMPTY = re.compile(r'\{\}')                 # fmt {}
PRINTF = re.compile(r'%[-+#0]*[0-9*]*(?:\.[0-9*]+)?[a-zA-Z%]')  # no space flag: '20 % less' is text
FMT = re.compile(r'\{(?::[^{}]*)?\}')                         # fmt {} {:.1f}
PRONOUNS = {'{he}', '{He}', '{him}', '{Him}', '{his}', '{His}', '{himself}', '{Himself}'}
CHOICE = re.compile(r'\{[^{}]*\|[^{}]*\}')  # {male|female}


def load(p: Path) -> dict:
    raw = p.read_bytes()
    if raw.startswith(b'\xff\xfe') or raw.startswith(b'\xfe\xff'):
        text = raw.decode('utf-16')
    else:
        text = raw.decode('utf-8-sig')
    if p.suffix.lower() == '.json':
        d = json.loads(text)
        if not isinstance(d, dict):
            raise ValueError('not a flat JSON object')
        return {str(k): v for k, v in d.items()}
    out = {}
    for line in text.splitlines():
        if not line or line.startswith('#') or '\t' not in line:
            continue
        k, v = line.split('\t', 1)
        out[k.replace('\\n', '\n')] = v.replace('\\n', '\n')
    return out


def ordered(s: str) -> list:
    f = FMT.findall(s)  # with fmt placeholders, % is plain text
    return f if f else PRINTF.findall(s)


def check(p: Path) -> int:
    try:
        d = load(p)
    except Exception as e:
        print(f'{p}: cannot read: {e}')
        return 1
    bad = 0
    for k, v in d.items():
        if k.startswith('_') or not isinstance(v, str) or not v:
            continue
        msgs = []
        nk = Counter(NAMED.findall(CHOICE.sub('', k)))
        nv = Counter(NAMED.findall(CHOICE.sub('', v)))
        ck, cv = CHOICE.findall(k), CHOICE.findall(v)
        # a pronoun ({he} {him} {his} ...) may be left out or become a gender choice like {ihn|sie}
        lost_only = nk - nv
        if nk != nv and not (nv - nk) and set(lost_only) <= PRONOUNS:
            nk = nv
        if nk != nv:
            lost, extra = nk - nv, nv - nk
            if lost: msgs.append('lost ' + ' '.join(lost.elements()))
            if extra: msgs.append('added ' + ' '.join(extra.elements()))
        if ordered(k) != ordered(v):
            msgs.append(f'printf/fmt placeholders differ: {ordered(k)} -> {ordered(v)}')
        if len(cv) < len(ck):
            msgs.append(f'gender choices: {len(ck)} in English, {len(cv)} in the translation')
        for c in cv:
            if c.count('|') != 1:
                msgs.append(f'gender choice {c} needs exactly two parts')
        if msgs:
            bad += 1
            print(f'{p.name}: "{k[:70]}"\n    ' + '\n    '.join(msgs))
    print(f'{p}: {len(d)} entries, {bad} with problems')
    return 1 if bad else 0


def main(args):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    if not args:
        print(__doc__)
        return 2
    files = []
    for a in args:
        q = Path(a)
        if q.is_dir():
            files += [f for f in sorted(q.rglob('*')) if f.suffix.lower() in ('.json', '.txt') and f.stem.lower() != 'language']
        else:
            files.append(q)
    rc = 0
    for f in files:
        rc |= check(f)
    return rc


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
