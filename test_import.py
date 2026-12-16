"""Run with python test_import.py after building. Only uses temporary fixtures."""
import json
import sqlite3
import subprocess
import tempfile
from pathlib import Path

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    chrome = root / 'fixtures/Chrome/Default'
    firefox = root / 'fixtures/Firefox/test.default'
    chrome.mkdir(parents=True)
    firefox.mkdir(parents=True)
    child = dict(name='Лес', url='https://forest.test/')
    (chrome / 'Bookmarks').write_text(json.dumps(dict(roots=dict(
        bar=dict(children=[child, child, dict(url='javascript:void(0)')])))))
    db = sqlite3.connect(chrome / 'History')
    db.executescript("""
        CREATE TABLE urls(url,title,hidden,last_visit_time);
        INSERT INTO urls VALUES ('https://lake.test','Lake',0,1);
    """)
    db.close()
    db = sqlite3.connect(firefox / 'places.sqlite')
    db.executescript("""
        CREATE TABLE moz_places(id,url,title,hidden,last_visit_date);
        CREATE TABLE moz_bookmarks(fk,title,type,dateAdded);
        INSERT INTO moz_places VALUES (1,'https://ridge.test','Ridge',0,2);
        INSERT INTO moz_bookmarks VALUES (1,'Peak',1,1);
    """)
    db.close()
    subprocess.run([Path(__file__).with_name('Vetra.exe').resolve(), '--test-import'],
                   cwd=root, check=True, timeout=30)
    a, b = json.loads((root / 'result.json').read_text(encoding='utf8'))
    assert a['marks'] == [dict(title='Лес', url=child['url'])]
    assert a['history'][0]['title'] == 'Lake'
    assert b['marks'][0]['title'] == 'Peak'
    assert b['history'][0]['title'] == 'Ridge'
    assert not (a['errors'] or b['errors'])
    print('Chrome and Firefox import passed')
