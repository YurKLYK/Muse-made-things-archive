from pathlib import Path
import re, struct
src=Path('rockbox/apps/materia/device/sprite_asset.c').read_text()
def vals(name):
    body=re.search(r'static const uint16_t '+name+r'\[\] = \{(.*?)\};',src,re.S).group(1)
    return [int(x) for x in re.findall(r'\d+',body)]
offsets,words=vals('row_offsets'),vals('span_words')
data=Path('rockbox/apps/materia/assets/sprites/noctis.ysp').read_bytes()
_,w,h,fx,fy,n,trans=struct.unpack_from('<4s4H2B',data)
palette=struct.unpack_from(f'<{n}H',data,16)
pixels=data[16+2*n:]
assert len(offsets)==fx*fy*h+1
for frame in range(fx*fy):
    for y in range(h):
        row=frame*h+y
        actual=[None]*w
        at=offsets[row]
        while at<offsets[row+1]:
            head=words[at]; at+=1
            x=head>>8; length=head&255
            assert 0<=x<w and x+length<=w
            actual[x:x+length]=words[at:at+length]; at+=length
        assert at==offsets[row+1]
        base=(frame//fx*h+y)*w*fx+(frame%fx)*w
        expected=[None if pixels[base+x]==trans else ((palette[pixels[base+x]]&255)<<8)|(palette[pixels[base+x]]>>8) for x in range(w)]
        assert actual==expected,(frame,y)
print(f'Exact 16-frame, {fx*fy*h} row RGB565 and transparency match; {len(offsets)*2+len(words)*2} asset bytes vs {len(pixels)} index bytes')
