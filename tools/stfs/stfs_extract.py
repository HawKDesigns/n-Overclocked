import sys, struct, os
BPL = [0xAA, 0x70E4, 0x4AF768]
def u24le(b): return b[0] | (b[1]<<8) | (b[2]<<16)
def u24be(b): return (b[0]<<16)|(b[1]<<8)|b[2]
def extract(path, out):
    d = open(path,'rb').read()
    hdr_size = struct.unpack('>I', d[0x340:0x344])[0]
    flags = d[0x37B]
    ro = flags & 1
    bpht = 1 if ro else 2
    ft_count = struct.unpack('<H', d[0x37C:0x37E])[0]
    ft_block = u24le(d[0x37E:0x381])
    total = struct.unpack('>I', d[0x395:0x399])[0]
    data_start = (hdr_size + 0xFFF) & ~0xFFF
    step0 = BPL[0] + bpht; step1 = BPL[1] + (BPL[0]+1)*bpht
    def b2o(bi):
        base = BPL[0]; blk = bi
        for _ in range(3):
            blk += ((bi + base)//base) * bpht
            if bi < base: break
            base *= BPL[0]
        return data_start + (blk << 12)
    def hashblk(bi):
        if bi < BPL[0]: return 0
        blk = (bi//BPL[0])*step0 + ((bi//BPL[1])+1)*bpht
        return blk if bi < BPL[1] else blk + bpht
    def next_block(bi):
        off = data_start + (hashblk(bi) << 12) + (bi % BPL[0]) * 0x18
        return u24be(d[off+0x15:off+0x18])
    entries = []
    blk = ft_block
    for _ in range(ft_count):
        o = b2o(blk)
        for m in range(0x40):
            e = d[o+m*0x40:o+(m+1)*0x40]
            if e[0] == 0: break
            nl = e[0x28] & 0x3F
            name = e[:nl].decode('latin1')
            isdir = bool(e[0x28] & 0x80)
            start = u24le(e[0x2F:0x32])
            diridx = struct.unpack('>h', e[0x32:0x34])[0]
            length = struct.unpack('>I', e[0x34:0x38])[0]
            entries.append((name, isdir, start, diridx, length))
        blk = next_block(blk)
        if blk == 0xFFFFFF: break
    paths = []
    for i,(name,isdir,start,diridx,length) in enumerate(entries):
        p = name if diridx == -1 else os.path.join(paths[diridx], name)
        paths.append(p)
        full = os.path.join(out, p)
        if isdir: os.makedirs(full, exist_ok=True); continue
        os.makedirs(os.path.dirname(full) or out, exist_ok=True)
        buf = bytearray(); b = start; rem = length
        while rem > 0 and b != 0xFFFFFF:
            n = min(0x1000, rem); off = b2o(b)
            buf += d[off:off+n]; rem -= n; b = next_block(b)
        open(full,'wb').write(buf)
        print(f"{length:10d}  {p}")
if __name__ == '__main__':
    extract(sys.argv[1], sys.argv[2])
