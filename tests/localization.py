"""Verify translations and format argument compatibility before packaging."""
from pathlib import Path
import json
import re

root = Path(__file__).resolve().parents[1] / 'src'
literal = r'"(?:[^"\\]|\\.)*"'
fmt = re.compile(r'%(?:%|[-+ #0]*\d*(?:\.\d+)?(?:ll|l|z)?[@dsiufg])')


def read(lang):
    file = root / 'app' / 'Resources' / f'{lang}.lproj' / 'Localizable.strings'
    result = {}
    for line in file.read_text(encoding='utf8').splitlines():
        item = re.fullmatch(fr'({literal}) = ({literal});', line)
        assert item, line
        key, value = map(json.loads, item.groups())
        assert key not in result and value, key
        assert fmt.findall(key) == fmt.findall(value), key
        assert key.count('%') == value.count('%') and key.count('\n') == value.count('\n'), key
        assert (key == value if lang == 'ru' else not re.search('[а-яА-ЯёЁ]', value)), key
        result[key] = value
    return result


en, ru = read('en'), read('ru')
assert en.keys() == ru.keys()
for folder in ('profiles', 'app'):
    for file in (root / folder).iterdir():
        if file.suffix not in ('.mm', '.h'):
            continue
        source = file.read_text(encoding='utf8')
        for key in re.findall(fr'(?:OT\(@|importText\()({literal})\)', source):
            assert json.loads(key) in en, (file, key)
print(f'PASS {len(en)} Russian and English strings, including format arguments')
