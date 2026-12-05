# SPDX-License-Identifier: GPL-2.0-or-later
# Writes a bionic property area (the pre-split, single-file layout of /dev/__properties__) from name=value
# files and arguments: mkprops.py OUT FILE... NAME=VALUE...
import struct,sys
PA_SIZE=128*1024; PROP_VALUE_MAX=92
props={}
for a in sys.argv[2:]:
  if '=' in a and not a.startswith('@'): k,v=a.split('=',1); props[k]=v; continue
  for line in open(a[1:] if a.startswith('@') else a, errors='replace'):
    line=line.strip()
    if not line or line.startswith('#') or '=' not in line or line.startswith('import'): continue
    k,v=line.split('=',1); k=k.strip(); v=v.strip()
    if k not in props or not k.startswith('ro.'): props[k]=v
data=bytearray(PA_SIZE-128)
used=0
def alloc(n):
  global used
  n=(n+3)&~3; off=used; used+=n; assert used<=len(data); return off
def new_bt(name):
  nb=name.encode(); off=alloc(20+len(nb)+1)
  struct.pack_into('<I',data,off,len(nb)); data[off+20:off+20+len(nb)]=nb; return off
root=alloc(20); alloc(PROP_VALUE_MAX)  # root node, then the dirty backup area
def key(o):
  n=struct.unpack_from('<I',data,o)[0]; return (n,bytes(data[o+20:o+20+n]))
def find(parent,name):
  # children BST of `parent`
  slot=parent+16
  nb=name.encode(); k=(len(nb),nb)
  cur=struct.unpack_from('<I',data,slot)[0]
  if not cur:
    o=new_bt(name); struct.pack_into('<I',data,slot,o); return o
  while True:
    ck=key(cur)
    if k==ck: return cur
    side=cur+8 if k<ck else cur+12
    nxt=struct.unpack_from('<I',data,side)[0]
    if not nxt:
      o=new_bt(name); struct.pack_into('<I',data,side,o); return o
    cur=nxt
for k,v in sorted(props.items()):
  node=root
  for seg in k.split('.'): node=find(node,seg)
  vb=v.encode(); kb=k.encode()
  if len(vb)>=PROP_VALUE_MAX:
    if not k.startswith('ro.'): vb=vb[:PROP_VALUE_MAX-1]
  pi=alloc(4+PROP_VALUE_MAX+len(kb)+1)
  data[pi+4+PROP_VALUE_MAX:pi+4+PROP_VALUE_MAX+len(kb)]=kb
  if len(vb)>=PROP_VALUE_MAX:
    lo=alloc(len(vb)+1); data[lo:lo+len(vb)]=vb
    msg=b'Must use __system_property_read_callback() to read'
    data[pi+4:pi+4+len(msg)]=msg; struct.pack_into('<I',data,pi+4+56,lo-pi)
    struct.pack_into('<I',data,pi,(len(msg)<<24)|(1<<16))
  else:
    data[pi+4:pi+4+len(vb)]=vb; struct.pack_into('<I',data,pi,len(vb)<<24)
  struct.pack_into('<I',data,node+4,pi)
hdr=struct.pack('<IIII',used,0,0x504f5250,0xfc6ed0ab)+bytes(112)
open(sys.argv[1],'wb').write(hdr+data)
print(len(props),'properties,',used,'bytes')
