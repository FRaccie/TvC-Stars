# Generates res/tvc.ico (original artwork: red/blue split, lightning bolt, "TvC"). usage: python tools/mkicon.py
from PIL import Image, ImageDraw, ImageFont, ImageFilter
def grad(w,h,a,b):
    g=Image.new('RGB',(w,h));d=ImageDraw.Draw(g)
    for y in range(h):
        t=y/(h-1);d.line([(0,y),(w,y)],fill=tuple(int(a[i]+(b[i]-a[i])*t) for i in range(3)))
    return g
def icon(N,text):
    S=4*N;im=Image.new('RGBA',(S,S),(0,0,0,0))
    red=grad(S,S,(235,52,48),(120,14,30));blue=grad(S,S,(40,110,255),(16,48,150))
    m=Image.new('L',(S,S),0);ImageDraw.Draw(m).polygon([(0,0),(S*0.62,0),(S*0.38,S),(0,S)],fill=255)
    body=Image.composite(red,blue,m).convert('RGBA')
    rr=Image.new('L',(S,S),0);ImageDraw.Draw(rr).rounded_rectangle([0,0,S-1,S-1],radius=int(S*0.22),fill=255)
    im.paste(body,(0,0),rr)
    d=ImageDraw.Draw(im)
    bolt=[(0.66,0.0),(0.74,0.0),(0.56,0.47),(0.66,0.47),(0.33,1.0),(0.47,0.53),(0.37,0.53)]
    sh=Image.new('RGBA',(S,S),(0,0,0,0));ImageDraw.Draw(sh).polygon([(x*S+S*0.02,y*S+S*0.02) for x,y in bolt],fill=(0,0,0,110))
    sh=sh.filter(ImageFilter.GaussianBlur(S*0.015));sh.putalpha(Image.composite(sh.getchannel('A'),Image.new('L',(S,S),0),rr));im=Image.alpha_composite(im,sh)
    d=ImageDraw.Draw(im);d.polygon([(x*S,y*S) for x,y in bolt],fill=(255,255,255,255))
    if text:
        f=ImageFont.truetype('C:/Windows/Fonts/bahnschrift.ttf',int(S*0.30));f.set_variation_by_name('Bold')
        for t,x,y in (('T',0.10,0.08),('C',0.66,0.58)):
            d.text((x*S+S*0.015,y*S+S*0.015),t,font=f,fill=(0,0,0,120));d.text((x*S,y*S),t,font=f,fill=(255,255,255,255))
    out=Image.new('RGBA',(S,S),(0,0,0,0));out=Image.alpha_composite(out,im)
    return out.resize((N,N),Image.LANCZOS)
sizes=[16,20,24,32,40,48,64,128,256];ims=[icon(n,n>=32) for n in sizes]
ims[-1].save('res/tvc.ico',sizes=[(n,n) for n in sizes],append_images=ims[:-1])
big=Image.new('RGBA',(256*2+40,256),(16,18,31,255));big.paste(ims[-1],(0,0),ims[-1]);x=276
for im in ims[:-2][::-1]:big.paste(im,(x,128-im.size[1]//2),im);x+=im.size[0]+8
big.save('res/preview.png')
