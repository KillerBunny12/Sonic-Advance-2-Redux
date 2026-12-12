def lz77_decompress(src, off=0, maxsize=1<<22):
    if src[off]!=0x10: return None
    size=src[off+1]|(src[off+2]<<8)|(src[off+3]<<16)
    if size==0 or size>maxsize: return None
    out=bytearray(); i=off+4
    try:
        while len(out)<size:
            flags=src[i]; i+=1
            for b in range(8):
                if len(out)>=size: break
                if flags&(0x80>>b):
                    v=(src[i]<<8)|src[i+1]; i+=2
                    n=(v>>12)+3; disp=(v&0xFFF)+1
                    if disp>len(out): return None
                    for _ in range(n): out.append(out[-disp])
                else:
                    out.append(src[i]); i+=1
    except IndexError: return None
    return bytes(out[:size]), i-off
