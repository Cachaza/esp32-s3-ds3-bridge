"""Send one command to the dual USB test while it is in serial mode."""
import sys
from pathlib import Path
import serial
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'tools'))
from board import receiver

COMMANDS={'status':'S','one':'1','two':'2','auto':'R'}
if len(sys.argv)!=2 or sys.argv[1] not in COMMANDS:
    raise SystemExit('Usage: send.py status|one|two|auto')
with serial.Serial(receiver(),115200,timeout=1) as s:
    s.reset_input_buffer()
    # Check the firmware first. The receiver uses other commands.
    s.write(b'S')
    status=s.readline().decode(errors='replace').strip()
    if not status.startswith('DUAL '):
        raise SystemExit('No answer from the dual USB test. Is the receiver firmware still installed?')
    print(status)
    if sys.argv[1]!='status':
        s.write(COMMANDS[sys.argv[1]].encode())
        try:
            print(s.readline().decode(errors='replace').strip())
        except serial.SerialException:
            print('Serial port closed. The board is switching to gamepad mode.')
