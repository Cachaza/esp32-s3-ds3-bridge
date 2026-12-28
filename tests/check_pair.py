"""Use an in-memory controller and a temporary directory, never a real HID."""
import os
from pathlib import Path
import sys
import tempfile
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import pair

class Controller:
    host=bytes.fromhex('020000000003')
    peer=bytes.fromhex('020000000001')
    writes=0
    def open_path(self, path):
        assert path==b'fixture'
    def get_feature_report(self,rid,size):
        if rid==0xf2:
            return bytes(4)+self.peer+bytes(7)
        if rid==0xf5:
            return b'\xf5\0'+self.host
        raise OSError('Simulated missing calibration')
    def send_feature_report(self,data):
        assert data[:2]==b'\xf5\0' and len(data)==8
        self.host=data[2:]
        self.writes+=1
        return len(data)

h=Controller()
original=h.host
cwd=Path.cwd()
with tempfile.TemporaryDirectory() as work, \
     patch.object(pair.hid,'enumerate',return_value=[dict(path=b'fixture',bus_type=1)]), \
     patch.object(pair.hid,'device',return_value=h), \
     patch.object(pair,'query',return_value='DS3 02:00:00:00:00:02'):
    try:
        os.chdir(work)
        pair.pair('identify')
        assert h.writes==0
        pair.pair('pair')
        pair.pair('pair')
        assert h.writes==1 and h.host==bytes.fromhex('020000000002')
        assert Path('.local/020000000001.host').read_bytes()==original
        pair.pair('restore')
        assert h.writes==2 and h.host==original
        studio=Path(f'{h.peer.hex()}-{original.hex()}.host')
        pair.pair('pair')
        studio.write_bytes(original)
        pair.pair('restore',studio)
        assert h.writes==4 and h.host==original
        for filename,contents in [(studio,b'bad'),(studio,b'123456'),(Path(f'020000000004-{original.hex()}.host'),original)]:
            filename.write_bytes(contents)
            try:
                pair.pair('restore',filename)
            except SystemExit as error:
                assert 'backup' in str(error)
            else:
                raise AssertionError('Mismatched backup accepted')
        h.peer=bytes.fromhex('020000000004')
        try:
            pair.pair('pair')
        except SystemExit as error:
            assert 'identify' in str(error)
        else:
            raise AssertionError('Mismatched controller accepted')
        assert h.writes==4
    finally:
        os.chdir(cwd)
print('PASS backup, verified pairing, repeat pairing, restore and peer mismatch')
