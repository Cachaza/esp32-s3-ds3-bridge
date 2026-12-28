"""Run one experiment on a board that identifies as the dual USB lab."""
import argparse
import sys
import time
from pathlib import Path
import serial
sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'tools'))
from board import receiver

COMMANDS={'status':'S','one':'1','two':'2','auto':'R','four':'F','bench':'B'}
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('command', choices=COMMANDS)
parser.add_argument('--uart', help='Explicit programming port for a UART-console build')
args=parser.parse_args()
port=args.uart or receiver()
with serial.Serial(port,115200,timeout=1) as s:
    # A programming bridge can reset the S3 on open. Wait for the lab's
    # status prefix. Ignore ROM boot messages and never arm an unknown app.
    # Three one-second reads allow a cold boot plus one missed query.
    status=""
    for attempt in range(3):
        s.write(b'S')
        deadline=time.monotonic()+1
        while time.monotonic()<deadline:
            status=s.readline().decode(errors='replace').strip()
            if status.startswith('DUAL mode=serial '):
                break
        if status.startswith('DUAL mode=serial '):
            break
    else:
        raise SystemExit('No dual USB lab reply. Check the console port and firmware.')
    print(status, flush=True)
    if args.command=='status':
        sys.exit(0)
    s.write(COMMANDS[args.command].encode())
    if args.command=='bench':
        # Allow the same wall time as a normal 30 s lab session.
        deadline=time.monotonic()+30
        while time.monotonic()<deadline:
            line=s.readline().decode(errors='replace').strip()
            if line:
                print(line,flush=True)
            if line=='BENCH PASS':
                sys.exit(0)
            if line=='BENCH FAIL' or 'panic' in line.lower():
                sys.exit(1)
        raise SystemExit('Benchmark timed out. Build with -DDS3_PAD_BENCH=ON.')
    try:
        print(s.readline().decode(errors='replace').strip())
    except serial.SerialException:
        print('Serial port closed. The board is switching to gamepad mode.')
