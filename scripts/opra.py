"""Build the offline, attributed oratory1990 subset from an OPRA database_v1.jsonl."""
import hashlib, json, sys
from pathlib import Path

def build(path):
    entries = [json.loads(line) for line in path.read_bytes().splitlines() if line]
    index = {kind: {e['id']: e['data'] for e in entries if e['type']==kind}
             for kind in ('product', 'vendor')}
    profiles = []
    for rec in entries:
        eq = rec['data']
        if rec['type'] != 'eq' or eq['author'] != 'oratory1990':
            continue
        item = index['product'][eq['product_id']]
        maker = index['vendor'][item['vendor_id']]['name']
        title = maker + ' ' + item['name']
        params = eq['parameters']
        preset = dict(name=title, details=eq['details'], preamp=params['gain_db'],
                      bands=[], author=eq['author'], source='OPRA', id=rec['id'])
        if eq.get('link'):
            assert eq['link'].startswith('https://')
            preset['link']=eq['link']
        assert -40 <= preset['preamp'] <= 12 and 0 < len(params['bands']) <= 32
        for band in params['bands']:
            kind=['peak_dip','low_shelf','high_shelf','low_pass','high_pass'].index(band['type'])
            if kind>=3:
                assert band['slope']==12
                preset['warning']='В OPRA задана крутизна 12 дБ/окт. Используется приближение Q ≈ 0,707. Сверьте с PDF.'
            b=dict(type=kind,hz=band['frequency'],db=band.get('gain_db',0),
                   q=band['q'] if kind<3 else 2**-0.5,enabled=True,channel=0)
            assert 5<=b['hz']<=22000 and -24<=b['db']<=24 and .1<=b['q']<=20
            preset['bands'].append(b)
        profiles.append(preset)
    profiles.sort(key=lambda p:(p['name'].casefold(),p['details'],p['id']))
    assert len(set(p['id'] for p in profiles))==len(profiles)>0
    print(hashlib.sha256(path.read_bytes()).hexdigest(),len(profiles),'profiles')
    return profiles

if __name__=='__main__':
    out=Path(__file__).resolve().parent.parent/'src'/'app'/'Resources'/'Catalog.json'
    out.write_text(json.dumps(build(Path(sys.argv[1])),ensure_ascii=False,separators=(',',':'))+'\n')
