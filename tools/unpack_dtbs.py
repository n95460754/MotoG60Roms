#!/usr/bin/env python3
"""Take the device trees out of the ROM images: unpack_dtbs.py ROM_DIR OUT_DIR (vendor_boot.img, dtbo.img, boot.img)."""
import struct,sys,os
rom,out=sys.argv[1:3]
v=open(rom+'/vendor_boot.img','rb').read()
print('vendor_boot',v[:8]);hv,pg,ka,ra,rs=struct.unpack('<5I',v[8:28]);cmd=v[28:28+2048].split(b'\0')[0]
tags,=struct.unpack('<I',v[2076:2080]);name=v[2080:2096];hs,ds=struct.unpack('<2I',v[2096:2104]);da,=struct.unpack('<Q',v[2104:2112])
print(dict(ver=hv,page=pg,kaddr=hex(ka),raddr=hex(ra),rsize=rs,tags=hex(tags),hdr=hs,dtbsize=ds,dtbaddr=hex(da)));print(cmd.decode())
al=lambda x:(x+pg-1)//pg*pg
dtb=v[al(hs)+al(rs):][:ds]
i=n=0
while i+8<=len(dtb) and dtb[i:i+4]==b'\xd0\r\xfe\xed':
  s=struct.unpack('>I',dtb[i+4:i+8])[0];open(f'{out}/base{n}.dtb','wb').write(dtb[i:i+s]);n+=1;i+=s
  while i<len(dtb) and dtb[i:i+4]!=b'\xd0\r\xfe\xed' and i%8: i+=1
print('base dtbs',n)
d=open(rom+'/dtbo.img','rb').read();m,ts,hsz,es,cnt,eo,p,ver=struct.unpack('>8I',d[:32]);print('dtbo',hex(m),cnt)
for k in range(cnt):
  s,o,i_,rev=struct.unpack('>4I',d[eo+k*es:eo+k*es+16]);open(f'{out}/ov{k}.dtbo','wb').write(d[o:o+s]);print(k,s,hex(i_),hex(rev))
b=open(rom+'/boot.img','rb').read();print('boot hdr ver',struct.unpack('<I',b[40:44]))
