#!/usr/bin/env python3
"""Generate deterministic JPEG / MJPEG-MP4 fixtures for WindClone tests.

Pure Python, no Pillow: baseline JPEG, 4:2:0, DC-only 8x8 colour blocks so the
guest decoder can reach 640x480 and 1280x720-with-downscale quickly.  The
MP4 writer emits a real ISO-BMFF file with stts/stsc/stsz/stco tables.
"""
import os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
MEDIA = os.path.normpath(os.path.join(HERE, "..", "..", "rootfs", "media"))

ZIG = [0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,
       27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,
       44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63]

class Bits:
    def __init__(self): self.buf=bytearray(); self.acc=0; self.n=0
    def put(self, code, length):
        for i in range(length-1,-1,-1):
            self.acc=(self.acc<<1)|((code>>i)&1); self.n+=1
            if self.n==8:
                self.buf.append(self.acc)
                if self.acc==0xFF: self.buf.append(0)
                self.acc=0; self.n=0
    def flush(self):
        if self.n: self.put((1<<(8-self.n))-1, 8-self.n)
        return bytes(self.buf)

def cat(v):
    a=abs(v); t=0
    while a: t+=1; a>>=1
    return (-v if v<0 else v) + ((1<<t)-1 if v<0 else 0), t

def seg(marker, payload): return bytes([0xFF,marker])+struct.pack('>H',len(payload)+2)+payload

def dht():
    # one DC table: 12 symbols (categories 0..11), 4-bit codes 0..11
    dc = bytes([0,0,0,12,0,0,0,0,0,0,0,0,0,0,0,0]) + bytes(range(12))
    # one AC table: only EOB (symbol 0), 1-bit code 0
    ac = bytes([1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0]) + bytes([0])
    return seg(0xC4, bytes([0x00])+dc+bytes([0x10])+ac)

def dqt():
    qt=bytes([1]*64)
    return seg(0xDB, bytes([0x00])+qt+bytes([0x01])+qt)

def block_code(bits, y, cb, cr):
    # DC coefficient for an 8x8 flat block is 8*value; qtable=1
    for v in (y, cb, cr):
        d = 8*v
        amp,t = cat(d)
        bits.put(t,4); bits.put(amp,t)
        bits.put(0,1)  # EOB

def ycc(r,g,b):
    y = max(0,min(255,int(round(0.299*r+0.587*g+0.114*b))))
    cb= max(0,min(255,int(round(-0.168736*r-0.331264*g+0.5*b+128))))
    cr= max(0,min(255,int(round(0.5*r-0.418688*g-0.081312*b+128))))
    return y,cb,cr

def make_jpeg(w, h, fn):
    # fn(bx,by) -> (r,g,b) for an 8x8 block (block coordinates)
    out = bytearray(b'\xFF\xD8')
    out += seg(0xE0, b'JFIF\x00\x01\x01\x00\x00\x01\x00\x01\x00\x00')
    out += dqt() + dht()
    out += seg(0xC0, struct.pack('>BHHB',8,h,w,3) + bytes([1,0x22,0,2,0x11,1,3,0x11,1]))
    out += seg(0xDA, bytes([3,1,0x00,2,0x00,3,0x00,0,63,0]))
    bits=Bits()
    mx=w//16; my=h//16
    for by in range(my):
        for bx in range(mx):
            blocks=[]
            for dy in range(2):
                for dx in range(2):
                    blocks.append(ycc(*fn(bx*2+dx, by*2+dy)))
            # chroma average of the 4 luma blocks' source colour
            r=g=b=0
            for dy in range(2):
                for dx in range(2):
                    c=fn(bx*2+dx,by*2+dy); r+=c[0]; g+=c[1]; b+=c[2]
            cy= ycc(r//4,g//4,b//4)
            for (yy,_,_) in blocks:
                block_code(bits, yy, 0, 0) if False else None
                # emit Y block with chroma zeros (chroma only at MCU end)
                amp,t=cat(8*yy); bits.put(t,4); bits.put(amp,t); bits.put(0,1)
            # Cb / Cr blocks (subsampled 8x8 covering the 16x16 MCU)
            amp,t=cat(8*cy[1]); bits.put(t,4); bits.put(amp,t); bits.put(0,1)
            amp,t=cat(8*cy[2]); bits.put(t,4); bits.put(amp,t); bits.put(0,1)
    out += bits.flush() + b'\xFF\xD9'
    return bytes(out)

def pattern(x,y,frame=0,shift=0):
    # moving vertical colour bars with a horizontal band
    band = ((x + frame*2) // 4) % 6
    colors=[(230,40,40),(240,150,20),(240,230,40),(40,200,70),(40,150,230),(150,50,220)]
    r,g,b=colors[band]
    if y >= 34: r,g,b = 230,230,240
    elif y == 0 or y == 32: r,g,b = 20,20,30
    return (max(0,min(255,r+shift)), max(0,min(255,g+shift)), max(0,min(255,b+shift)))

def box(tag, data): return struct.pack('>I',len(data)+8)+tag+data
def full(tag, data): return struct.pack('>I',1)+tag+struct.pack('>Q',len(data)+16)+data

def make_mp4(frames, fps, w, h, faststart=False):
    ftyp = box(b'ftyp', b'isom\x00\x00\x02\x00isomiso2mp41')
    mdat_payload=b''.join(frames)
    mdat_size=8+len(mdat_payload)
    data_off=len(ftyp)+8
    ftyp += box(b'ftyp', b'isom') if False else b''
    mdat_hdr = struct.pack('>I', mdat_size)+b'mdat'
    n=len(frames); scale=fps*1000; delta=1000
    tkhd = full(b'tkhd', b'\x00\x00\x00\x03'+b'\x00'*60+struct.pack('>II',w<<16,h<<16))
    mdhd = full(b'mdhd', struct.pack('>IIIII',0,0,0,scale,n*delta)+b'\x00\x00\x00\x00')
    hdlr = full(b'hdlr', b'\x00'*8+b'vide'+b'\x00'*12+b'VideoHandler\x00')
    vmhd = full(b'vmhd', b'\x00\x00\x00\x01'+b'\x00'*8)
    dref = box(b'dref', struct.pack('>I',1)+full(b'url ', b'\x00\x00\x00\x01'))
    dinf = box(b'dinf', dref)
    stsd = box(b'stsd', struct.pack('>II',0,1)+box(b'jpeg', b'\x00'*6+struct.pack('>H',1)+b'\x00'*16+struct.pack('>HH',w,h)))
    stts = box(b'stts', struct.pack('>IIII',0,1,n,delta))
    stsc = box(b'stsc', struct.pack('>IIIII',0,1,1,n,1))
    stsz = box(b'stsz', struct.pack('>III',0,0,n)+b''.join(struct.pack('>I',len(f)) for f in frames))
    stco = box(b'stco', struct.pack('>III',0,1,data_off))
    stbl = box(b'stbl', stsd+stts+stsc+stsz+stco)
    minf = box(b'minf', vmhd+dinf+stbl)
    mdia = box(b'mdia', mdhd+hdlr+minf)
    trak = box(b'trak', tkhd+mdia)
    mvhd = full(b'mvhd', struct.pack('>IIII',0,0,scale,n*delta)+b'\x00\x00\x00\x00'+b'\x00'*80+struct.pack('>I',0x00010000))
    moov = box(b'moov', mvhd+trak)
    if faststart:
        # moov before mdat: data_off points past ftyp+moov+mdat_hdr
        data_off = len(ftyp) + len(moov) + 8
        # rebuild stco with correct offset
        stco = box(b'stco', struct.pack('>III',0,1,data_off))
        stbl = box(b'stbl', stsd+stts+stsc+stsz+stco)
        minf = box(b'minf', vmhd+dinf+stbl)
        mdia = box(b'mdia', mdhd+hdlr+minf)
        trak = box(b'trak', tkhd+mdia)
        mvhd = full(b'mvhd', struct.pack('>IIII',0,0,scale,n*delta)+b'\x00\x00\x00\x00'+b'\x00'*80+struct.pack('>I',0x00010000))
        moov = box(b'moov', mvhd+trak)
        return ftyp+moov+mdat_hdr+mdat_payload
    return ftyp+mdat_hdr+mdat_payload+moov

def main():
    os.makedirs(MEDIA, exist_ok=True)
    j640 = make_jpeg(640,480, lambda x,y: pattern(x,y,0))
    open(os.path.join(MEDIA,'demo640.jpg'),'wb').write(j640)
    j720 = make_jpeg(1280,720, lambda x,y: pattern(x,y,0))
    open(os.path.join(MEDIA,'demo720.jpg'),'wb').write(j720)
    frames=[make_jpeg(128,80, lambda x,y,f=f: pattern(x,y,f)) for f in range(30)]
    mp4=make_mp4(frames,32,128,80)
    open(os.path.join(MEDIA,'demo30.mp4'),'wb').write(mp4)
    hdframes=[make_jpeg(640,480, lambda x,y,f=f: pattern(x,y,f)) for f in range(4)]
    hdmp4=make_mp4(hdframes,4,640,480)
    open(os.path.join(MEDIA,'demo_hd.mp4'),'wb').write(hdmp4)
    # Longer continuous-playback fixture (10 s @ 30 fps)
    longframes=[make_jpeg(320,240, lambda x,y,f=f: pattern(x,y,f)) for f in range(600)]
    longmp4=make_mp4(longframes,30,320,240)
    open(os.path.join(MEDIA,'demo_long.mp4'),'wb').write(longmp4)
    # Faststart (moov at head) fixture for early-decode validation
    fastframes=[make_jpeg(128,80, lambda x,y,f=f: pattern(x,y,f)) for f in range(30)]
    fastmp4=make_mp4(fastframes,30,128,80,faststart=True)
    open(os.path.join(MEDIA,'demo_fast.mp4'),'wb').write(fastmp4)
    print('demo640.jpg',len(j640),'demo720.jpg',len(j720),'demo30.mp4',len(mp4),'demo_hd.mp4',len(hdmp4),'demo_long.mp4',len(longmp4),'demo_fast.mp4',len(fastmp4))

if __name__=='__main__':
    main()
