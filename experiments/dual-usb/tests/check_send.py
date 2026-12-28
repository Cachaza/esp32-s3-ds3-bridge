"""Simulate serial responses without opening a device."""
import contextlib
import io
from pathlib import Path
import runpy
import sys
from unittest.mock import patch

def run(command, lines):
    tool=Path(__file__).resolve().parents[1]/'tools'/'send.py'
    with patch('serial.Serial') as serial, patch.object(sys,'argv',[str(tool),'--uart','test-port',command]), contextlib.redirect_stdout(io.StringIO()):
        port=serial.return_value.__enter__.return_value
        port.readline.side_effect=lines
        try:
            runpy.run_path(str(tool),run_name='__main__')
        except SystemExit as result:
            success=result.code==0
        else:
            success=True
        serial.assert_called_once_with('test-port',115200,timeout=1)
        return success,[call.args[0] for call in port.write.call_args_list]

ok=b'DUAL mode=serial reset=1 last=none\n'
assert run('bench',[b'boot\n',ok,b'BENCH RAM only\n',b'BENCH PASS\n'])==(True,[b'S',b'B'])
assert run('bench',[ok,b'BENCH FAIL\n'])==(False,[b'S',b'B'])
assert run('auto',[ok,b'DUAL starting pads=2\n'])==(True,[b'S',b'R'])
assert run('four',[ok,b'DUAL starting pads=4\n'])==(True,[b'S',b'F'])
with patch('time.monotonic',side_effect=[0,0,2]*3):
    assert run('auto',[b'DS3 mode=listening\n']*3)==(False,[b'S']*3)
print('PASS UART boot messages, benchmark result, automatic trigger and wrong firmware')
