"""Save USB inputs and probe data for a Linux UHID replay. Remove the radio address."""
import hid, pathlib, sys, time
import watch  # nonexclusive on macOS

root=pathlib.Path(sys.argv[1])
root.mkdir(parents=True,exist_ok=True)
paths=[d['path'] for d in hid.enumerate(0x54c,0x9cc)
       if d['product_string']=='S3 DualShock 3 Bridge' and d['usage']==5]
if len(paths)!=1: raise SystemExit('Expected one bridge')
h=hid.device()
h.open_path(paths[0])
desc=bytes(h.get_report_descriptor())
(root/'descriptor').write_bytes(desc)
print('descriptor',len(desc))
for rid,size in ((2,37),(18,16),(163,49)):
    r=bytes(h.get_feature_report(rid,size))
    if len(r)!=size or r[0]!=rid: raise SystemExit(f'Feature {rid} needs {size} bytes, got {len(r)}. Check the firmware.')
    if rid==18: r=r[:1]+bytes.fromhex('010000000002')+r[7:]
    (root/f'feature{rid}').write_bytes(r)
    print(r.hex())
# Match the three-minute interactive controller test.
deadline=time.monotonic()+180
print('Move the right stick to capture two positions.',flush=True)
for i in range(2):
    while time.monotonic()<deadline:
        r=bytes(h.read(64,500))
        if not r: raise SystemExit('Input timed out')
        if len(r)==64 and r[0]==1 and (not i or r[3]!=prev): break
    else: raise SystemExit('No right-stick change within 180 seconds')
    (root/f'input{i}').write_bytes(r)
    prev=r[3]
    print(r.hex(),flush=True)
