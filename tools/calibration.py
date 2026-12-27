"""Read-only motion calibration. See DsHidMini docs/MOTION.md, page A0."""
import struct

def decode(identity, page):
    if (len(identity)!=49 or identity[:2]!=b'\0\1' or len(page)!=64
        or page[:2]!=b'\0\xef' or page[2:5]!=identity[2:5] or page[5:8]!=b'\3\1\xa0'):
        raise ValueError('Unexpected motion feature response')
    count=identity[37]
    if not 0<count<=len(identity)-38:
        raise ValueError('Invalid motion field list')
    fields=identity[38:38+count]
    x,gx,y,gy,z,gz,yaw,trim=struct.unpack_from('>8H',page,17)
    if not all(0<g<v<1024 for v,g in ((x,gx),(y,gy),(z,gz))) or not 0<yaw<1024 or trim>255:
        raise ValueError('Invalid factory calibration')
    if 7 not in fields:
        trim=0
    return (x,y,z,x-gx,y-gy,z-gz,trim)

def header(h):
    try:
        ident=bytes(h.get_feature_report(1,49))
        # Select the calibration read page. hidapi includes the report ID.
        select=bytes.fromhex('ef 00 00 00 03 01 a0')+bytes(41)
        if h.send_feature_report(select)!=len(select):
            raise ValueError('Page selection failed')
        values=decode(ident,bytes(h.get_feature_report(0xef,64)))
    except (OSError,ValueError) as err:
        print(f'{err}. Using nominal accelerometer scale and no hardware trim.')
        return ''
    print('Factory motion scale loaded. Hardware yaw trim:',bool(values[-1]))
    return ('#define DS3_SCALE {'+','.join(map(str,values[:6]))+'}\n'
            f'#define DS3_TRIM {values[-1]}\n')
