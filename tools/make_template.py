"""Writes TRANSLATION_TEMPLATE.txt for translators from GERMAN.txt (same texts, same order): English<TAB>English.
Run after every change to GERMAN.txt:  python -I tools/make_template.py
The template stays in the repo only; tools/package.ps1 does not ship it."""
from pathlib import Path

folder = Path(__file__).resolve().parent.parent / 'data/SKSE/Plugins/Polyglot/MCMReplacer'
out = ['# MCM Replacer - translation template for Polyglot. Copy this file to <LANGUAGE>.txt in the same folder',
       '# (e.g. SPANISH.txt), UTF-8. Each line: English<TAB>your translation - replace only the text after the tab.',
       '# Keep {0} {1} ... (numbers/names) and \\n (new line). _name = the language as shown in the menu, _by = your name.',
       '# Check it with: python -I tools/check_translations.py <your file>',
       '# Without Polyglot the menu also reads this file from Data\\PrismaUI\\views\\MCMReplacer\\lang\\<LANGUAGE>.txt.',
       '_name\tYour language',
       '_by\tYour name']
for line in (folder / 'GERMAN.txt').read_text(encoding='utf-8-sig').splitlines():
    if not line or line.startswith('#') or '\t' not in line:
        continue
    key = line.split('\t', 1)[0]
    if key.startswith('_'):
        continue
    out.append(f'{key}\t{key}')
(folder / 'TRANSLATION_TEMPLATE.txt').write_text('\n'.join(out) + '\n', encoding='utf-8')
print(folder / 'TRANSLATION_TEMPLATE.txt', len(out) - 7, 'texts')
