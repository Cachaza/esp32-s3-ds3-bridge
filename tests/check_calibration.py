"""Exercise the documented field-07 and plain DS3 feature layouts."""
from pathlib import Path
import struct
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from calibration import decode

identity=bytearray(49)
identity[1]=1
identity[37:42]=bytes([4,0,1,2,7])
page=bytearray(64)
page[1]=0xef
page[5:8]=bytes([3,1,0xa0])
struct.pack_into('>8H',page,17,508,397,503,387,511,396,521,119)
assert decode(identity,page)==(508,503,511,111,116,115,119)
identity[37]=3
assert decode(identity,page)[-1]==0
for offset in (1,2,7,17,31):
    invalid=bytearray(page)
    invalid[offset]^=0xff
    try:
        decode(identity,invalid)
    except ValueError:
        continue
    raise AssertionError(f'Bad calibration byte {offset} accepted')
print('PASS DS3 field list, trim, sensor scale and invalid calibration pages')
