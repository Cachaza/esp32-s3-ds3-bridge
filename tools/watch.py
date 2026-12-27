"""Read macOS HID input and the read-only bridge diagnostic report."""
import hid, time, struct, ctypes, sys
if sys.platform=="darwin":
    # Observe without claiming exclusive access from games.
    ctypes.CDLL(hid.__file__).hid_darwin_set_open_exclusive(0)
def unpack_ds4(report):
    """Normalize DS4 wire order to the original bridge log format."""
    if len(report)!=64 or report[0]!=1:
        raise ValueError(f'Expected a 64-byte USB input report 1, received {len(report)} bytes, ID {report[0]}')
    face=report[5]
    buttons=((face>>5)&3)|((face>>2)&4)|((face>>4)&8)|(report[6]<<4)|((report[7]&1)<<12)
    return report[:5]+report[8:10]+bytes([face&15])+buttons.to_bytes(2,'little')

def watch():
    deadline=time.monotonic()+8
    while time.monotonic()<deadline:
        for d in hid.enumerate(0x054c,0x09cc):
            if d['product_string']=='S3 DualShock 3 Bridge' and d['usage_page']==1 and d['usage']==5:
                print('USB gamepad',d['usage_page'],d['usage'],hex(d['vendor_id']),hex(d['product_id']),flush=True)
                h=hid.device()
                h.open_path(d['path'])
                return monitor(h)
        time.sleep(0.1)
    raise SystemExit('Gamepad not enumerated')

def monitor(h):
    total=0
    last=None
    next_status=0
    print('scans ids fhs allowed last_lmp setup ctrl intr enable handshake inputs invalid rx tx crc late mapped temp10',flush=True)
    while True:
        try:
            r=bytes(h.read(64,500))
            if r:
                r=unpack_ds4(r)
                total+=1
                if r!=last:
                    print('input',r.hex(),flush=True)
                last=r
            if time.monotonic()>=next_status:
                raw=bytes(h.get_feature_report(0xd0,61))
                if len(raw)==61:
                    more=bytes(h.get_feature_report(0xd1,13))
                    print('stat',*struct.unpack('<15I',raw[1:]),*struct.unpack('<IIi',more[1:]),flush=True)
                else: print('short feature',raw.hex(),flush=True)
                next_status=time.monotonic()+1
        except OSError as e:
            print('HID stream ended',e,'reports',total,flush=True)
            return
if __name__=='__main__': watch()
