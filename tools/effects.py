"""Log the bridge's six feedback counters and four raw DS3 sensor words."""
import time,struct,hid
import watch  # nonexclusive HID on macOS
deadline=time.monotonic()+180
while time.monotonic()<deadline:
    paths=[d['path'] for d in hid.enumerate(0x54c,0x9cc)
           if d['product_string']=='S3 DualShock 3 Bridge' and d['usage']==5]
    if len(paths)==1: break
    time.sleep(.1)
else: raise SystemExit('Bridge did not appear')
h=hid.device()
h.open_path(paths[0])
print('seconds out writes motors tx on ack raw_x raw_y raw_z raw_yaw',flush=True)
start=time.monotonic()
last=None
while time.monotonic()<deadline:
    try:
        report=bytes(h.get_feature_report(0xd2,41))
    except OSError:
        break
    data=struct.unpack('<10I',report[1:])
    if data!=last:
        print(round(time.monotonic()-start,3),*data,flush=True)
        last=data
    time.sleep(.02)
