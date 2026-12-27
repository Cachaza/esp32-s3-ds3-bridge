"""Portable serial console for a bridge in standby or maintenance."""
import os
import sys
import serial
from serial.tools.list_ports import comports

def receiver():
    ports=[p.device for p in comports() if (p.vid,p.pid)==(0x303a,0x1001)]
    port=os.environ.get('DS3_PORT')
    if port:
        ports=[p for p in ports if p==port]
    if len(ports)!=1:
        raise SystemExit(f'Expected one native Serial/JTAG port, found {len(ports)}. Turn off the DS3, check USB and set DS3_PORT to the receiver port.')
    return ports[0]

def query(cmd):
    with serial.Serial(receiver(),115200,timeout=1) as s:
        s.reset_input_buffer()
        s.write(cmd.encode())
        for line in iter(s.readline,b''):
            if line.startswith(b'DS3 '):
                return line.decode().strip()
    raise SystemExit('No bridge response. Check the firmware and USB port.')

if __name__=='__main__':
    commands={'status':'S','pause':'M','arm':'A','test':'T'}
    if len(sys.argv)!=2 or sys.argv[1] not in commands:
        raise SystemExit('Usage: board.py status|pause|arm|test')
    cmd=commands[sys.argv[1]]
    state=query('S')
    print(state)
    if cmd!='S':
        if ('mode=listening' in state)!=(cmd=='M'):
            raise SystemExit('Pause requires listening. Arm and test require maintenance.')
        with serial.Serial(receiver(),115200,timeout=1) as s:
            s.write(cmd.encode())
            # Keep the native USB port open through delivery. A restart
            # or switch to HID can remove it while reading the first byte.
            try:
                reply=s.read(1)
            except serial.SerialException:
                reply=b''
            if not reply and cmd=='A':
                print(query('S'))
