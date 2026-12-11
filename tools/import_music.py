#!/usr/bin/env python3
"""Import a folder of .m4a/.mp3 files into the SkeuSE phone's iOS 6 music library over SSH (iproxy 2222:22).
Usage: tools/import_music.py <folder>   (needs: pip install mutagen). Copies files to iTunes_Control/Music/F00..F49 and writes
rows into MediaLibrary.sqlitedb (no ML3 virtual-table access needed: playlists are untouched)."""
import os, sys, re, time, random, sqlite3, subprocess, tempfile, shutil
from mutagen import File as MFile

SSH = ['work/se_tools/SSHRD_Script/Darwin/sshpass', '-p', 'alpine', 'ssh', '-o', 'UserKnownHostsFile=/dev/null', '-o', 'StrictHostKeyChecking=no',
       '-o', 'HostKeyAlgorithms=+ssh-rsa', '-o', 'PubkeyAcceptedAlgorithms=+ssh-rsa', '-p', '2222', 'root@127.0.0.1']
ML = '/var/mobile/Media/iTunes_Control'
def sh(cmd, stdin=None, capture=False):
    r = subprocess.run(SSH + [cmd], stdin=stdin, capture_output=capture, check=True)
    return r.stdout

def tags(path):
    f = MFile(path, easy=True)
    t = lambda k, d='': (f.tags.get(k) or [d])[0] if f and f.tags else d
    base = os.path.splitext(os.path.basename(path))[0]
    title, artist = (base.rsplit(' - ', 1) + [''])[:2] if ' - ' in base else (base, '')
    num = lambda s: int(re.match(r'\d+', s).group()) if s and re.match(r'\d+', s) else 0
    info = f.info if f else None
    return dict(title=t('title', title), artist=t('artist', artist), album=t('album', ''), albumartist=t('albumartist', ''),
                genre=t('genre', ''), track=num(t('tracknumber')), disc=num(t('discnumber')), year=num(t('date')),
                ms=int((info.length if info else 0) * 1000), br=int(getattr(info, 'bitrate', 0) or 0), sr=float(getattr(info, 'sample_rate', 0) or 0))

def main(folder):
    files = sorted(os.path.join(folder, n) for n in os.listdir(folder) if n.lower().endswith(('.m4a', '.mp3', '.aac')))
    tmp = tempfile.mkdtemp()
    for n in ('MediaLibrary.sqlitedb', 'MediaLibrary.sqlitedb-wal', 'MediaLibrary.sqlitedb-shm'):
        with open(f'{tmp}/{n}', 'wb') as o: subprocess.run(SSH + [f'cat {ML}/iTunes/{n} 2>/dev/null'], stdout=o)
    db = sqlite3.connect(f'{tmp}/MediaLibrary.sqlitedb')
    db.execute('PRAGMA wal_checkpoint(TRUNCATE)'); db.execute('PRAGMA journal_mode=WAL')
    if os.environ.get('RESET'):
        for t in ('item','item_extra','item_stats','item_search','album','item_artist','album_artist','genre','sort_map','location_kind'): db.execute(f'delete from {t}')
        sh(f'rm -rf {ML}/Music/F*')
    db.execute("insert or replace into base_location(base_location_id,path) values(3840,'iTunes_Control/Music')")
    now = int(time.time())
    kind = db.execute("select location_kind_id from location_kind where kind='MPEG audio file'").fetchone()
    if not kind:
        db.execute("insert into location_kind(kind) values('MPEG audio file')")
        kind = db.execute("select location_kind_id from location_kind where kind='MPEG audio file'").fetchone()
    kid = kind[0]
    items = []
    for i, p in enumerate(files):
        tg = tags(p); tg['path'] = p; tg['loc'] = f'F{i % 50:02d}/{"".join(random.choices("ABCDEFGHIJKLMNOPQRSTUVWXYZ", k=4))}{os.path.splitext(p)[1].lower()}'
        items.append(tg)
    names = {}
    def order(n):
        names.setdefault(n, None); return n
    for t in items:
        for k in ('title', 'artist', 'album', 'albumartist', 'genre'): order(t[k] or '')
    existing = {r[0]: (r[1], r[2]) for r in db.execute('select name,name_order,name_section from sort_map')}
    allnames = sorted(set(names) | set(existing), key=lambda s: re.sub(r'^(the|a|an) ', '', s.lower()))
    for rank, n in enumerate(allnames):
        c = re.sub(r'^(the|a|an) ', '', n.lower())[:1]
        sec = ord(c) - 97 if 'a' <= c <= 'z' else 26
        db.execute('insert or replace into sort_map(name,name_order,name_section,sort_key) values(?,?,?,?)', (n, (rank + 1) * 1000, sec, n.lower().encode('utf-16-be')))
    so = lambda n: db.execute('select name_order,name_section from sort_map where name=?', (n,)).fetchone()
    pid = lambda: random.getrandbits(62)
    def ent(table, col, key, extra=''):
        r = db.execute(f'select {table}_pid from {table} where {col}=?', (key,)).fetchone() if table != 'genre' else db.execute('select genre_id from genre where genre=?', (key,)).fetchone()
        if r: return r[0]
        if table == 'genre':
            return db.execute('insert into genre(genre,grouping_key) values(?,?)', (key, key.lower().encode())).lastrowid
        q = pid(); db.execute(f'insert into {table}({table}_pid,{col},sort_{col},grouping_key) values(?,?,?,?)', (q, key, key, key.lower().encode())); return q
    for t in items:
        sh(f'mkdir -p {ML}/Music/{t["loc"].split("/")[0]}')
        with open(t['path'], 'rb') as f: sh(f'cat > {ML}/Music/{t["loc"]}', stdin=f)
        size = os.path.getsize(t['path'])
        aa = t['albumartist'] or t['artist']
        ia, al, aap = ent('item_artist', 'item_artist', t['artist']), None, ent('album_artist', 'album_artist', aa)
        al = db.execute('select album_pid from album where album=? and album_artist_pid=?', (t['album'], aap)).fetchone()
        if al: al = al[0]
        else:
            al = pid(); db.execute('insert into album(album_pid,album,sort_album,album_artist_pid,grouping_key) values(?,?,?,?,?)', (al, t['album'], t['album'], aap, t['album'].lower().encode()))
        gid = ent('genre', 'genre', t['genre'])
        ip = pid(); to, ts = so(t['title']); ao, as_ = so(t['artist']); lo, ls = so(t['album']); go, gs = so(t['genre']); aao, aas = so(aa)
        db.execute('''insert into item(item_pid,media_type,title_order,title_order_section,item_artist_pid,item_artist_order,item_artist_order_section,album_pid,album_order,
            album_order_section,album_artist_pid,album_artist_order,album_artist_order_section,genre_id,genre_order,genre_order_section,disc_number,track_number,location_kind_id,base_location_id)
            values(?,8,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,3840)''', (ip, to, ts, ia, ao, as_, al, lo, ls, aap, aao, aas, gid, go, gs, t['disc'], t['track'], kid))
        db.execute('''insert into item_extra(item_pid,title,sort_title,location,extension,date_created,date_modified,file_size,media_kind,year,total_time_ms,duration,bit_rate,sample_rate,location_type)
            values(?,?,?,?,?,?,?,?,1,?,?,?,?,?,1179208773)''', (ip, t['title'], t['title'], t['loc'], 3 if t['loc'].endswith('.mp3') else 1, now, now, size, t['year'], t['ms'], t['ms'] // 1000, t['br'] // 1000, t['sr']))
        db.execute('insert into item_stats(item_pid) values(?)', (ip,))
        db.execute('insert into item_search(item_pid) values(?)', (ip,))
        print('added', t['title'], '-', t['artist'])
    db.execute('update album set representative_item_pid=(select min(item_pid) from item where item.album_pid=album.album_pid) where representative_item_pid=0')
    db.commit()
    # readers open with readonly_shm=1 and fail without -wal/-shm; ship the pair made while the connection is open
    for n in ('-wal', '-shm'): shutil.copy(f'{tmp}/MediaLibrary.sqlitedb{n}', f'{tmp}/keep{n}')
    db.close()
    sh('killall Music MobileMusicPlayer mediaserverd 2>/dev/null; rm -f ' + f'{ML}/iTunes/MediaLibrary.sqlitedb-journal {ML}/iTunes/MediaLibrary.sqlitedb-wal {ML}/iTunes/MediaLibrary.sqlitedb-shm')
    with open(f'{tmp}/MediaLibrary.sqlitedb', 'rb') as f: sh(f'cat > {ML}/iTunes/MediaLibrary.sqlitedb', stdin=f)
    for n in ('-wal', '-shm'):
        with open(f'{tmp}/keep{n}', 'rb') as f: sh(f'cat > {ML}/iTunes/MediaLibrary.sqlitedb{n}', stdin=f)
    # mediaserverd resolves ipod-library items as /var/mobile/Media/<Fxx/NAME>
    sh(f'cd /var/mobile/Media; for d in iTunes_Control/Music/F*; do b=${{d##*/}}; [ -e $b ] || ln -s /var/mobile/Media/$d $b; done')
    sh(f'chown -R mobile:mobile {ML}; sync')
    shutil.rmtree(tmp)

if __name__ == '__main__': main(sys.argv[1])
