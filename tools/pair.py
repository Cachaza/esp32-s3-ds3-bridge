"""Read the USB DS3 identity and save/verify its F5 host setting."""
import hid, pathlib, sys
import calibration
from board import query

def read(h, rid, size):
    data = bytes(h.get_feature_report(rid,size))
    if len(data)!=size: raise SystemExit(f'Short DS3 feature report {rid:#x}, got {len(data)}, need {size}. Check cable.')
    return data

def pair(cmd,backup=None):
    if backup is not None and cmd!='restore': raise SystemExit('Only restore accepts a backup path.')
    paths = {d['path'] for d in hid.enumerate(0x054c,0x0268) if d['bus_type']==1}
    if len(paths)!=1: raise SystemExit('Connect exactly one DS3 by USB.')
    h=hid.device()
    h.open_path(paths.pop())
    peer = read(h,0xf2,17)[4:10]
    previous = read(h,0xf5,8)[2:]
    if peer in (bytes(6), b'\xff'*6): raise SystemExit('Invalid controller address.')
    save=pathlib.Path('.local')/(peer.hex()+'.host')
    if cmd=='show':
        print('DS3',peer.hex(':'),'host',previous.hex(':'))
        return
    if cmd=='identify':
        pathlib.Path('.local').mkdir(mode=0o700,exist_ok=True)
        pathlib.Path('.local/peer.h').write_text('#define DS3_PEER {'+','.join(map(str,peer))+'}\n'+calibration.header(h))
        if read(h,0xf5,8)[2:]!=previous: raise SystemExit('Saved host changed unexpectedly')
        print('Local DS3 filter prepared. Rebuild before pairing.')
        return
    if cmd=='pair':
        header=pathlib.Path('.local/peer.h')
        if not header.is_file() or not header.read_text().startswith('#define DS3_PEER {'+','.join(map(str,peer))+'}'):
            raise SystemExit('Run identify for this DS3, build and flash before pairing.')
        line=query('?')
        if not line.startswith('DS3 '): raise SystemExit('Receiver did not identify itself')
        host=bytes.fromhex(line[4:].replace(':',''))
        if len(host)!=6 or host in (bytes(6), b'\xff'*6): raise SystemExit('Invalid receiver address')
        if not save.exists():
            with save.open('xb') as f: f.write(previous)
        elif previous not in (save.read_bytes(),host): raise SystemExit('Different pairing found. Preserve it first.')
    elif cmd=='restore':
        if backup is not None: save=pathlib.Path(backup)
        host=save.read_bytes()
        if backup is not None and save.name!=f'{peer.hex()}-{host.hex()}.host':
            raise SystemExit('Studio backup does not match this controller or its contents.')
        if len(host)!=6: raise SystemExit('Invalid backup')
    else: raise SystemExit('Usage: pair.py show|identify|pair|restore')
    if previous!=host and h.send_feature_report(b'\xf5\x00'+host)!=8:
        raise SystemExit('DS3 write failed')
    if read(h,0xf5,8)[2:]!=host: raise SystemExit('DS3 host verification failed')
    print('DS3 saved host verified',host.hex(':'))

if __name__=='__main__':
    if not (len(sys.argv)==2 and sys.argv[1] in ('show','identify','pair','restore') or
            len(sys.argv)==3 and sys.argv[1]=='restore'):
        raise SystemExit('Usage: pair.py show|identify|pair|restore [Studio.host]')
    pair(*sys.argv[1:])
