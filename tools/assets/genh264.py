#!/usr/bin/env python3
"""Generate a small valid H.264 constrained-baseline I_PCM MP4 fixture."""
import os, struct
HERE=os.path.dirname(os.path.abspath(__file__))
OUT=os.path.join(HERE,'..','..','rootfs','media','demo_h264.mp4')
class HBit:
    def __init__(self): self.bits=[]
    def put(self,v,n):
        for i in range(n-1,-1,-1): self.bits.append((v>>i)&1)
    def ue(self,v):
        v+=1; n=v.bit_length()-1; self.bits += [0]*n; self.put(v,n+1)
    def se(self,v): self.ue(2*v-1 if v>0 else -2*v)
    def rbsp(self):
        self.bits.append(1)
        while len(self.bits)%8: self.bits.append(0)
        out=bytearray()
        for i in range(0,len(self.bits),8):
            b=0
            for j in range(8): b=(b<<1)|self.bits[i+j]
            out.append(b)
        return bytes(out)
def ebsp(rbsp):
    out=bytearray(); z=0
    for c in rbsp:
        if z>=2 and c<=3: out.append(3); z=0
        out.append(c); z=z+1 if c==0 else 0
    return bytes(out)
def nal(h,r): return bytes([h])+ebsp(r)
def lp(p): return struct.pack('>I',len(p))+p
def ycc(r,g,b):
    y=max(0,min(255,int(round(0.299*r+0.587*g+0.114*b))))
    cb=max(0,min(255,int(round(-0.168736*r-0.331264*g+0.5*b+128))))
    cr=max(0,min(255,int(round(0.5*r-0.418688*g-0.081312*b+128))))
    return y,cb,cr
def pat(x,y,f):
    cols=[(230,40,40),(40,200,70),(40,150,230),(150,50,220)]
    r,g,b=cols[((x+f*2)//3)%4]
    if y>=8: r,g,b=230,230,240
    return r,g,b
def sps(wm,hm):
    b=HBit(); b.put(66,8); b.put(0,8); b.put(30,8); b.ue(0); b.ue(0); b.ue(2)
    b.ue(0); b.put(0,1); b.ue(wm-1); b.ue(hm-1); b.put(1,1); b.put(1,1); b.put(0,1); b.put(0,1)
    return nal(0x67,b.rbsp())
def pps():
    b=HBit(); b.ue(0); b.ue(0); b.put(0,1); b.put(0,1); b.ue(0); b.ue(0); b.ue(0)
    b.put(0,1); b.put(0,2); b.se(0); b.se(0); b.se(0); b.put(0,1); b.put(0,1); b.put(0,1)
    return nal(0x68,b.rbsp())
def frame(wm,hm,f):
    b=HBit(); b.ue(0); b.ue(7); b.ue(0); b.put(0,4); b.ue(0); b.put(0,1); b.put(0,1); b.se(0)
    bits=list(b.bits); rb=bytearray()
    def add_ue(v):
        v+=1; n=v.bit_length()-1; bits.extend([0]*n)
        for i in range(n,-1,-1): bits.append((v>>i)&1)
    def flush():
        while len(bits)%8: bits.append(0)
        for i in range(0,len(bits),8):
            val=0
            for j in range(8): val=(val<<1)|bits[i+j]
            rb.append(val)
        bits.clear()
    for my in range(hm):
        for mx in range(wm):
            add_ue(25); flush()
            for yy in range(16):
                for xx in range(16):
                    y,_,_=ycc(*pat(mx*2+xx//8,my*2+yy//8,f)); rb.append(y)
            for yy in range(8):
                for xx in range(8):
                    _,cb,_=ycc(*pat(mx*2+xx//4,my*2+yy//4,f)); rb.append(cb)
            for yy in range(8):
                for xx in range(8):
                    _,_,cr=ycc(*pat(mx*2+xx//4,my*2+yy//4,f)); rb.append(cr)
    rb.append(0x80)
    return nal(0x65,bytes(rb))
def box(t,d): return struct.pack('>I',len(d)+8)+t+d
def full(t,d): return struct.pack('>I',1)+t+struct.pack('>Q',len(d)+16)+d
def main():
    wm,hm,n,fps=8,5,3,5
    s,p=sps(wm,hm),pps()
    samples=[lp(s)+lp(p)+lp(frame(wm,hm,f)) for f in range(n)]
    ftyp=box(b'ftyp',b'isom\x00\x00\x02\x00isomiso2avc1mp41')
    payload=b''.join(samples); off=len(ftyp)+8
    mdat=struct.pack('>I',8+len(payload))+b'mdat'+payload
    scale=fps*1000; delta=1000; w=wm*16; h=hm*16
    tkhd=full(b'tkhd',b'\x00\x00\x00\x03'+b'\x00'*60+struct.pack('>II',w<<16,h<<16))
    mdhd=full(b'mdhd',struct.pack('>IIIII',0,0,0,scale,n*delta)+b'\x00'*4)
    hdlr=full(b'hdlr',b'\x00'*8+b'vide'+b'\x00'*12+b'VideoHandler\x00')
    vmhd=full(b'vmhd',b'\x00\x00\x00\x01'+b'\x00'*8)
    dinf=box(b'dinf',box(b'dref',struct.pack('>I',1)+full(b'url ',b'\x00\x00\x00\x01')))
    avcc=box(b'avcC',bytes([1,66,0,30,0xff,0xe1])+struct.pack('>H',len(s))+s+bytes([1])+struct.pack('>H',len(p))+p)
    vis=(b'\x00'*6+struct.pack('>H',1)+b'\x00'*16+struct.pack('>HH',w,h)+struct.pack('>II',0x00480000,0x00480000)+struct.pack('>I',0)+struct.pack('>H',1)+b'\x00'*32+struct.pack('>H',0x18)+struct.pack('>h',-1))
    stsd=box(b'stsd',struct.pack('>II',0,1)+box(b'avc1',vis+avcc))
    stts=box(b'stts',struct.pack('>IIII',0,1,n,delta))
    stsc=box(b'stsc',struct.pack('>IIIII',0,1,1,n,1))
    stsz=box(b'stsz',struct.pack('>III',0,0,n)+b''.join(struct.pack('>I',len(x)) for x in samples))
    stco=box(b'stco',struct.pack('>III',0,1,off))
    stbl=box(b'stbl',stsd+stts+stsc+stsz+stco)
    minf=box(b'minf',vmhd+dinf+stbl)
    mdia=box(b'mdia',mdhd+hdlr+minf)
    trak=box(b'trak',tkhd+mdia)
    mvhd=full(b'mvhd',struct.pack('>IIII',0,0,scale,n*delta)+b'\x00'*4+b'\x00'*80+struct.pack('>I',0x00010000))
    moov=box(b'moov',mvhd+trak)
    data=ftyp+mdat+moov
    open(OUT,'wb').write(data)
    print('demo_h264.mp4',len(data),'size',w,h,'frames',n)
if __name__=='__main__': main()
