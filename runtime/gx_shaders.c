/* GX shaders shared by every back end. GLSL 4.30 (OpenGL) or 4.50 (Vulkan, compiled to SPIR-V by glslang).
   Differences are macros: resource bindings, vertex index name, clip-space depth range. */
#include "rb.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>

static const char*HEAD_GL="#version 430\n#define VK 0\n#define BIND(n) binding=n\n#define TXB 0\n#define VID gl_VertexID\n";
static const char*HEAD_DX="#version 450\n#define VK 1\n#define DX 1\n#define BIND(n) set=0,binding=n\n#define TXB 2\n#define VID gl_VertexIndex\n";
static const char*HEAD_VK="#version 450\n#define VK 1\n#define BIND(n) set=0,binding=n\n#define TXB 2\n#define VID gl_VertexIndex\n";
static const char*HEAD_VKSW="#version 450\n#define VK 1\n#define TXSW 1\n#define BIND(n) set=0,binding=n\n#define TXB 2\n#define VID gl_VertexIndex\n";
static const char*head(int api){static int sw=-1;if(sw<0)sw=getenv("TVC_VKTXSW")!=0;return api==2?HEAD_DX:api==1?(sw?HEAD_VKSW:HEAD_VK):HEAD_GL;}
#define EARLY "layout(early_fragment_tests) in;\n"
static const char*UBDECL=
"layout(std140,BIND(1)) uniform UBk{vec4 proj[2];ivec4 ch[2];vec4 amb[2];vec4 mat[2];ivec4 tg[8];ivec4 cfg;vec4 zp;vec4 olp;\n"
" ivec4 u_tev[16];ivec4 creg[4];ivec4 kreg[4];ivec4 u_swp[4];ivec4 u_misc;ivec4 u_ind[4];ivec4 u_iss[2];ivec4 imr[6];ivec4 tdim[8];ivec4 fogi;vec4 fogf;ivec4 xtra;};\n";

static const char*VSB=
"#if DX\nlayout(std140,BIND(0)) uniform XFb{vec4 xf4[448];};\n#define XFR(a) xf4[(a)>>2][(a)&3]\n#else\nlayout(std430,BIND(0)) readonly buffer XF{float xf[];};\n#define XFR(a) xf[a]\n#endif\n"
"layout(location=0)in vec3 pos;layout(location=1)in vec3 nrm;layout(location=2)in vec4 c0;layout(location=3)in vec4 c1;\n"
"layout(location=4)in vec4 t01;layout(location=5)in vec4 t23;layout(location=6)in vec4 t45;layout(location=7)in vec4 t67;\n"
"layout(location=8)in uvec4 mia;layout(location=9)in uvec4 mib;layout(location=10)in uvec4 mic;\n"
"layout(location=0)out vec4 col0;layout(location=1)out vec4 col1;layout(location=2)out vec3 tc[8];\n"
"vec4 prj(vec3 e){if(proj[1].z<0.5)return vec4(proj[0].x*e.x+proj[0].y*e.z,proj[0].z*e.y+proj[0].w*e.z,proj[1].x*e.z+proj[1].y,-e.z);return vec4(proj[0].x*e.x+proj[0].y,proj[0].z*e.y+proj[0].w,proj[1].x*e.z+proj[1].y,1.0);}\n"
"vec4 row(int a){return vec4(XFR(a),XFR(a+1),XFR(a+2),XFR(a+3));}\n"
"vec4 ucol(float f){uint u=floatBitsToUint(f);return vec4((u>>24)&255u,(u>>16)&255u,(u>>8)&255u,u&255u)/255.0;}\n"
"float lit(int cc,vec3 p,vec3 n,int l,out vec3 lc,out float la){int b=0x600+l*16;vec4 c=ucol(XFR(b+3));lc=c.rgb;la=c.a;\n"
" vec3 lp=vec3(XFR(b+10),XFR(b+11),XFR(b+12)),ld=vec3(XFR(b+13),XFR(b+14),XFR(b+15));vec3 v=lp-p;float d2=dot(v,v),d=sqrt(d2);vec3 vn=v/max(d,1e-6);\n"
" int df=(cc>>7)&3;float dif=df==0?1.0:(df==1?dot(n,vn):max(0.0,dot(n,vn)));float at=1.0;\n"
" if(((cc>>9)&1)!=0){if(((cc>>10)&1)!=0){float cs=max(0.0,dot(vn,-ld));at=max(0.0,XFR(b+4)+XFR(b+5)*cs+XFR(b+6)*cs*cs)/(XFR(b+7)+XFR(b+8)*d+XFR(b+9)*d2);}\n"
"  else{float nl=dot(n,lp);at=nl>0.0?1.0:0.0;float nh=max(0.0,dot(n,ld));at*=max(0.0,XFR(b+4)+XFR(b+5)*nh+XFR(b+6)*nh*nh)/(XFR(b+7)+XFR(b+8)*nh+XFR(b+9)*nh*nh);}}\n"
" return dif*at;}\n"
"vec4 chan(int i,vec4 vc,vec3 p,vec3 n,bool hasvc){int cc=ch[i].x,ac=ch[i].y;vec4 m=((cc&1)!=0&&hasvc)?vc:mat[i];vec4 ma=((ac&1)!=0&&hasvc)?vc:mat[i];\n"
" vec3 rc=m.rgb;float ra=ma.a;\n"
" if((cc&2)!=0){vec3 a=((cc&64)!=0&&hasvc)?vc.rgb:amb[i].rgb;for(int l=0;l<8;l++){int bit=l<4?(2+l):(7+l);if(((cc>>bit)&1)!=0){vec3 lc;float la;a+=lit(cc,p,n,l,lc,la)*lc;}}rc=m.rgb*clamp(a,0.0,1.0);}\n"
" if((ac&2)!=0){float a=((ac&64)!=0&&hasvc)?vc.a:amb[i].a;for(int l=0;l<8;l++){int bit=l<4?(2+l):(7+l);if(((ac>>bit)&1)!=0){vec3 lc;float la;a+=lit(ac,p,n,l,lc,la)*la;}}ra=ma.a*clamp(a,0.0,1.0);}\n"
" return vec4(rc,ra);}\n"
"void main(){int r=int(mia.x)*4;vec4 p4=vec4(pos,1.0);vec3 e=vec3(dot(row(r),p4),dot(row(r+4),p4),dot(row(r+8),p4));\n"
" int nb=0x400+(int(mia.x)&31)*3;vec3 n=normalize(vec3(dot(vec3(XFR(nb),XFR(nb+1),XFR(nb+2)),nrm),dot(vec3(XFR(nb+3),XFR(nb+4),XFR(nb+5)),nrm),dot(vec3(XFR(nb+6),XFR(nb+7),XFR(nb+8)),nrm))+1e-9);\n"
" vec4 c=prj(e);\n"
" if(olp.x>0.0){vec4 c2=prj(e-n*0.02);vec2 d=c2.xy/c2.w-c.xy/c.w;float l=length(d*olp.yz);if(l>1e-6)c.xy+=d*olp.yz/l*olp.x*2.0/olp.yz*c.w;}\n"
" c.z=(2.0*zp.y/16777215.0-1.0)*c.w+2.0*zp.x/16777215.0*c.z;\n"
"#if VK\n c.z=(c.z+c.w)*0.5;\n#endif\n gl_Position=c;\n"
" col0=chan(0,c0,e,n,(cfg.y&1)!=0);col1=chan(1,c1,e,n,(cfg.y&2)!=0);\n"
" vec2 T[8]=vec2[8](t01.xy,t01.zw,t23.xy,t23.zw,t45.xy,t45.zw,t67.xy,t67.zw);uint TM[8]=uint[8](mia.y,mia.z,mia.w,mib.x,mib.y,mib.z,mib.w,mic.x);\n"
" for(int i=0;i<8;i++){if(i>=cfg.x){tc[i]=vec3(0);continue;}int info=tg[i].x;int src=(info>>7)&31,typ=(info>>4)&7;vec4 s;\n"
"  if(src==0)s=p4;else if(src==1)s=vec4(nrm,1.0);else if(src==2)s=vec4(col0.rg,1.0,1.0);else if(src>=5&&src<=12)s=vec4(T[src-5],1.0,1.0);else s=vec4(0,0,1,1);\n"
"  if(((info>>2)&1)==0)s.z=1.0;vec3 o;\n"
"  if(typ==0){int m=int(TM[i])*4;o.x=dot(row(m),s);o.y=dot(row(m+4),s);o.z=((info>>1)&1)!=0?dot(row(m+8),s):1.0;}\n"
"  else if(typ==1){o=tc[max(0,((info>>12)&7))];}else{o=vec3((typ==2?col0:col1).rg,1.0);}\n"
"  if(cfg.z!=0&&typ==0){int pm=0x500+(tg[i].y&63)*4;vec3 q=((tg[i].y>>8)&1)!=0?normalize(o):o;vec4 q4=vec4(q,1.0);o=vec3(dot(row(pm),q4),dot(row(pm+4),q4),dot(row(pm+8),q4));}\n"
"  if(((info>>1)&1)==0)o.z=1.0;tc[i]=o;}}\n";

static const char*UBER_DEFS=
"#define TEV(i) u_tev[i]\n#define SWP(i) u_swp[i]\n#define MISC u_misc\n#define IND(i) u_ind[(i)>>2][(i)&3]\n#define ISS(i) u_iss[(i)>>2][(i)&3]\n#define IREF xtra.x\n";

static const char*FSB=
"layout(location=0)in vec4 col0;layout(location=1)in vec4 col1;layout(location=2)in vec3 tc[8];\n"
"layout(BIND(TXB)) uniform sampler2D tx[8];\n"
"#if DX||TXSW\nvec4 TX(int m,vec2 c){switch(m){case 0:return texture(tx[0],c);case 1:return texture(tx[1],c);case 2:return texture(tx[2],c);case 3:return texture(tx[3],c);case 4:return texture(tx[4],c);case 5:return texture(tx[5],c);case 6:return texture(tx[6],c);}return texture(tx[7],c);}\n"
"ivec2 TXS(int m){switch(m){case 0:return textureSize(tx[0],0);case 1:return textureSize(tx[1],0);case 2:return textureSize(tx[2],0);case 3:return textureSize(tx[3],0);case 4:return textureSize(tx[4],0);case 5:return textureSize(tx[5],0);case 6:return textureSize(tx[6],0);}return textureSize(tx[7],0);}\n"
"#else\n#define TX(m,c) texture(tx[m],c)\n#define TXS(m) textureSize(tx[m],0)\n#endif\n"
"layout(location=0)out vec4 o;\n"
"vec4 crs(int m,vec2 uv){vec2 sz=vec2(TXS(m));vec2 p=uv*sz-0.5;vec2 f=fract(p);p=floor(p)+0.5;vec2 w0=f*(-0.5+f*(1.0-0.5*f)),w1=1.0+f*f*(-2.5+1.5*f),w2=f*(0.5+f*(2.0-1.5*f)),w3=f*f*(-0.5+0.5*f);\n"
" vec2 w12=w1+w2;vec2 a=(p-1.0)/sz,b=(p+w2/w12)/sz,c=(p+2.0)/sz;\n"
" vec4 r0=TX(m,vec2(a.x,a.y))*w0.x+TX(m,vec2(b.x,a.y))*w12.x+TX(m,vec2(c.x,a.y))*w3.x;vec4 r1=TX(m,vec2(a.x,b.y))*w0.x+TX(m,vec2(b.x,b.y))*w12.x+TX(m,vec2(c.x,b.y))*w3.x;\n"
" vec4 r2=TX(m,vec2(a.x,c.y))*w0.x+TX(m,vec2(b.x,c.y))*w12.x+TX(m,vec2(c.x,c.y))*w3.x;return clamp(r0*w0.y+r1*w12.y+r2*w3.y,0.0,1.0);}\n"
"ivec4 sw(ivec4 c,int t){ivec4 q=SWP(t);return ivec4(c[q.x],c[q.y],c[q.z],c[q.w]);}\n"
"int kfrac(int k){return k==0?255:(8-k)*32;}\n"
"ivec3 kc(int k){if(k<8)return ivec3(kfrac(k));if(k<12)return ivec3(0);if(k<16)return kreg[(k-12)&3].rgb;return ivec3(kreg[(k-16)&3][((k-16)>>2)&3]);}\n"
"int ka(int k){if(k<8)return kfrac(k);if(k<16)return 0;return kreg[(k-16)&3][((k-16)>>2)&3];}\n"
"bool acmp(int f,int a,int r){return f==0?false:f==1?a<r:f==2?a==r:f==3?a<=r:f==4?a>r:f==5?a!=r:f==6?a>=r:true;}\n"
"void main(){ivec4 R[4]=ivec4[4](creg[0],creg[1],creg[2],creg[3]);ivec2 prevc=ivec2(0);\n"
" for(int s=0;s<min(MISC.x,16);s++){int ce=TEV(s).x,ae=TEV(s).y,od=TEV(s).z,ks=TEV(s).w;\n"
"  ivec4 t=ivec4(255);{vec3 q=tc[(od>>3)&7];vec2 uv=q.xy/(q.z==0.0?1.0:q.z);int ic=IND(s);ivec2 dim=max(tdim[od&7].xy,ivec2(1));ivec2 fx=ivec2(floor(uv*vec2(dim)*128.0));\n"
"   if(ic!=0){int bt=ic&3,fm=(ic>>2)&3,bi=(ic>>4)&7,mid=(ic>>9)&15,sw=(ic>>13)&7,tw=(ic>>16)&7;int im=(IREF>>(6*bt))&7,icr=(IREF>>(6*bt+3))&7;\n"
"    vec3 iq=tc[icr];vec2 iuv=iq.xy/(iq.z==0.0?1.0:iq.z);iuv/=vec2(float(1<<ISS(bt*2)),float(1<<ISS(bt*2+1)));\n"
"    ivec3 it=ivec3(round(TX(im,iuv).abg*255.0));if(fm==1)it&=31;else if(fm==2)it&=15;else if(fm==3)it&=7;int bv=fm==0?-128:1;\n"
"    if((bi&1)!=0)it.x+=bv;if((bi&2)!=0)it.y+=bv;if((bi&4)!=0)it.z+=bv;ivec2 tr=ivec2(0);\n"
"    if(mid>=1&&mid<=3){int m=(mid-1)*2;tr=ivec2(it.x*imr[m].x+it.y*imr[m].y+it.z*imr[m].z,it.x*imr[m+1].x+it.y*imr[m+1].y+it.z*imr[m+1].z)>>3;int sh=imr[m].w;tr=sh>=0?(tr>>sh):(tr<<(-sh));}\n"
"    else if(mid>=5){int m=((mid&3)-1)*2;if(m>=0){tr=(mid<9)?(fx*it.x)>>8:(fx*it.y)>>8;int sh=imr[m].w;tr=sh>=0?(tr>>sh):(tr<<(-sh));}}\n"
"    int ws[8]=int[8](0,256,128,64,32,16,0,0);if(sw==6)fx.x=0;else if(sw>0)fx.x&=(ws[sw]<<7)-1;if(tw==6)fx.y=0;else if(tw>0)fx.y&=(ws[tw]<<7)-1;\n"
"    fx+=tr;if(((ic>>20)&1)!=0)fx+=prevc;uv=(vec2(fx)/128.0)/vec2(dim);}\n"
"   prevc=fx;if(((od>>6)&1)!=0)t=ivec4(round((((xtra.y>>(od&7))&1)!=0?crs(od&7,uv):TX(od&7,uv))*255.0));if(((xtra.z>>(od&7))&1)!=0)t=ivec4(255);}\n"
"  int cn=(od>>7)&7;ivec4 ras=cn==0?ivec4(round(col0*255.0)):cn==1?ivec4(round(col1*255.0)):ivec4(0);\n"
"  ras=sw(ras,ae&3);t=sw(t,(ae>>2)&3);ivec3 K=kc(ks&31);int KA=ka((ks>>5)&31);\n"
"  ivec3 CI[16]=ivec3[16](R[0].rgb,ivec3(R[0].a),R[1].rgb,ivec3(R[1].a),R[2].rgb,ivec3(R[2].a),R[3].rgb,ivec3(R[3].a),t.rgb,ivec3(t.a),ras.rgb,ivec3(ras.a),ivec3(255),ivec3(128),K,ivec3(0));\n"
"  int AI[8]=int[8](R[0].a,R[1].a,R[2].a,R[3].a,t.a,ras.a,KA,0);\n"
"  ivec3 a=CI[(ce>>12)&15]&255,b=CI[(ce>>8)&15]&255,c=CI[(ce>>4)&15]&255,d=CI[ce&15];int bias=(ce>>16)&3,sc=(ce>>20)&3;ivec3 rc;\n"
"  if(bias==3){int f=(sc<<1)|((ce>>18)&1);ivec3 m;\n"
"   if(f<6){int av=f<2?a.r:f<4?(a.r|a.g<<8):(a.r|a.g<<8|a.b<<16),bv=f<2?b.r:f<4?(b.r|b.g<<8):(b.r|b.g<<8|b.b<<16);bool ok=(f&1)==0?av>bv:av==bv;m=ok?c:ivec3(0);}\n"
"   else m=ivec3(((f&1)==0)?greaterThan(a,b):equal(a,b))*c;rc=d+m;}\n"
"  else{ivec3 cv=c+(c>>7);ivec3 l=(a*(256-cv)+b*cv);int bv=bias==1?128:bias==2?-128:0;ivec3 v=(d<<8)+(((ce>>18)&1)!=0?-l:l)+ivec3(bv<<8);\n"
"   int s2=sc==0?0:sc==1?1:sc==2?2:-1;v=s2>=0?(v<<s2):(v>>1);rc=(v+ivec3(128))>>8;}\n"
"  int aa=AI[(ae>>13)&7]&255,ab=AI[(ae>>10)&7]&255,ac=AI[(ae>>7)&7]&255,ad=AI[(ae>>4)&7];int abi=(ae>>16)&3,asc=(ae>>20)&3,ra;\n"
"  if(abi==3){int f=(asc<<1)|((ae>>18)&1);bool ok=(f&1)==0?aa>ab:aa==ab;ra=ad+(ok?ac:0);}\n"
"  else{int cv=ac+(ac>>7);int l=aa*(256-cv)+ab*cv;int bv=abi==1?128:abi==2?-128:0;int v=(ad<<8)+(((ae>>18)&1)!=0?-l:l)+(bv<<8);int s2=asc==0?0:asc==1?1:asc==2?2:-1;v=s2>=0?(v<<s2):(v>>1);ra=(v+128)>>8;}\n"
"  if(((ce>>19)&1)!=0)rc=clamp(rc,0,255);else rc=clamp(rc,-1024,1023);if(((ae>>19)&1)!=0)ra=clamp(ra,0,255);else ra=clamp(ra,-1024,1023);\n"
"  R[(ce>>22)&3]=ivec4(rc,R[(ce>>22)&3].a);R[(ae>>22)&3].a=ra;}\n"
" ivec4 f=R[0]&255;int ac=MISC.y;bool p0=acmp((ac>>16)&7,f.a,ac&255),p1=acmp((ac>>19)&7,f.a,(ac>>8)&255);int lg=(ac>>22)&3;\n"
" bool pass=lg==0?(p0&&p1):lg==1?(p0||p1):lg==2?(p0!=p1):(p0==p1);if(!pass)discard;\n"
" if(fogi.x!=0){int zc=int(gl_FragCoord.z*16777215.0);float ze=fogi.x>=8?fogf.x*float(zc)/16777216.0:fogf.x*16777216.0/float(fogi.y-(zc>>fogi.z));float fg=clamp(ze-fogf.y,0.0,1.0);int ft=fogi.x&7;\n"
"  if(ft==4)fg=1.0-exp2(-8.0*fg);else if(ft==5)fg=1.0-exp2(-8.0*fg*fg);else if(ft==6)fg=exp2(-8.0*(1.0-fg));else if(ft==7){fg=1.0-fg;fg=exp2(-8.0*fg*fg);}\n"
"  int iv=int(round(fg*256.0));ivec3 fc=ivec3((fogi.w>>16)&255,(fogi.w>>8)&255,fogi.w&255);f.rgb=(f.rgb*(256-iv)+fc*iv)>>8;}\n"
" o=vec4(f)/255.0;if(MISC.z==1)o=vec4(vec3(o.a),1.0);if(MISC.z==2)o=vec4(0.0,1.0,0.0,1.0);\n"
"#if DX\n if(xtra.w==12345)o+=col0+col1+vec4(tc[0]+tc[1]+tc[2]+tc[3]+tc[4]+tc[5]+tc[6]+tc[7],0.0);\n#endif\n}\n";

/* post: fullscreen triangle; rect maps it to a source sub-rectangle; prm = per pass parameters */
static const char*PC_DECL="#if DX\nlayout(std140,BIND(3)) uniform PCb{vec4 rect;vec4 prm;};\n#elif VK\nlayout(push_constant) uniform PC{vec4 rect;vec4 prm;};\n#else\nuniform vec4 rect;uniform vec4 prm;\n#endif\n";
static const char*PVS="layout(location=0)out vec2 uv;layout(location=1)out vec2 pp;void main(){vec2 p=vec2((VID<<1)&2,VID&2);pp=p;uv=rect.xy+p*rect.zw;gl_Position=vec4(p*2.0-1.0,0,1);\n#if DX\ngl_Position.y=-gl_Position.y;\n#endif\n}\n";
static const char*PIN="layout(location=0)in vec2 uv;layout(location=1)in vec2 pp;layout(BIND(0)) uniform sampler2D s;layout(location=0)out vec4 o;\n";
/* EFB copy format conversion: prm.x mode, prm.y intensity, prm.z no alpha */
static const char*CFS="void main(){vec4 c=texture(s,uv);if(prm.z!=0.0)c.a=1.0;int mode=int(prm.x);\n"
"float I=prm.y!=0.0?dot(c.rgb,vec3(0.257,0.504,0.098))+16.0/255.0:c.r;\n"
"if(mode==1)o=vec4(I);else if(mode==2)o=vec4(vec3(I),c.a);else if(mode==3)o=vec4(c.a);else if(mode==4)o=vec4(c.g);else if(mode==5)o=vec4(c.b);else if(mode==6)o=vec4(vec3(c.r),c.g);else if(mode==7)o=vec4(vec3(c.g),c.b);else o=c;}\n";
/* present: prm.x filter (0 none 1 CAS 2 CRT), prm.y sharpness 0..1 */
static const char*PFS="void main(){vec2 t=1.0/vec2(textureSize(s,0));vec3 c=texture(s,uv).rgb;int mode=int(prm.x);\n"
" if(mode==1){vec3 a=texture(s,uv+vec2(0,-t.y)).rgb,b=texture(s,uv+vec2(-t.x,0)).rgb,d=texture(s,uv+vec2(t.x,0)).rgb,e=texture(s,uv+vec2(0,t.y)).rgb;\n"
"  vec3 mn=min(c,min(min(a,b),min(d,e))),mx=max(c,max(max(a,b),max(d,e)));vec3 amp=sqrt(clamp(min(mn,2.0-mx)/max(mx,1e-4),0.0,1.0));\n"
"  vec3 w=amp*(-1.0/mix(8.0,5.0,prm.y));c=clamp((c+w*(a+b+d+e))/(1.0+4.0*w),0.0,1.0);}\n"
" else if(mode==2){float ln=pp.y*480.0;float sl=0.62+0.38*pow(abs(cos(3.14159*ln)),1.6);int mx=int(gl_FragCoord.x)%3;\n"
"  vec3 mk=mx==0?vec3(1.0,0.8,0.8):mx==1?vec3(0.8,1.0,0.8):vec3(0.8,0.8,1.0);vec2 q=pp-0.5;float vg=1.0-dot(q,q)*0.45;c=c*sl*mk*1.35*vg;}\n"
" o=vec4(c,1.0);}\n";
static const char*MFS="void main(){o=texture(s,uv);}\n";

static char vs_b[3][16384],fs_b[3][2][24576],post_b[3][4][8192];
const char*gx_vs_src(int api){char*b=vs_b[api];if(!*b)snprintf(b,sizeof vs_b[0],"%s%s%s",head(api),UBDECL,VSB);return b;}
const char*gx_fs_src(int api,int early){char*b=fs_b[api][!!early];if(!*b)snprintf(b,sizeof fs_b[0][0],"%s%s%s%s%s",head(api),early?EARLY:"",UBDECL,UBER_DEFS,FSB);return b;}
const char*gx_post_src(int api,int which){char*b=post_b[api][which&3];if(!*b){const char*h=head(api);
  if(which==0)snprintf(b,8192,"%s%s%s",h,PC_DECL,PVS);else snprintf(b,8192,"%s%s%s%s",h,PC_DECL,PIN,which==1?CFS:which==2?PFS:MFS);}return b;}

/* specialized fragment shader: the per-draw TEV setup (B = BP registers) baked in as constants */
static void cat(char**o,const char*fmt,...){va_list a;va_start(a,fmt);*o+=vsprintf(*o,fmt,a);va_end(a);}
char*gx_spec_src(int api,const uint32_t*B,int early){static char src[3][32768];char*o=src[api];char*s0=o;int ns=((B[0]>>10)&15)+1;
 cat(&o,"%s%s%s",head(api),early?EARLY:"",UBDECL);
 cat(&o,"const ivec4 c_tev[16]=ivec4[16](");
 for(int st=0;st<16;st++){if(st<ns){uint32_t ord=B[0x28+st/2]>>((st&1)*12);uint32_t ks=B[0xF6+st/2];
   cat(&o,"ivec4(%d,%d,%d,%d)",(int)(B[0xC0+st*2]&0xFFFFFF),(int)(B[0xC1+st*2]&0xFFFFFF),(int)(ord&0x3FF),(st&1)?(int)(((ks>>14)&31)|((ks>>19)&31)<<5):(int)(((ks>>4)&31)|((ks>>9)&31)<<5));}
  else cat(&o,"ivec4(0)");cat(&o,st<15?",":");\n");}
 cat(&o,"const ivec4 c_swp[4]=ivec4[4](");for(int i=0;i<4;i++){uint32_t a2=B[0xF6+2*i],b2=B[0xF7+2*i];cat(&o,"ivec4(%d,%d,%d,%d)%s",(int)(a2&3),(int)((a2>>2)&3),(int)(b2&3),(int)((b2>>2)&3),i<3?",":");\n");}
 cat(&o,"const ivec4 c_misc=ivec4(%d,%d,0,0);\n",ns,(int)(B[0xF3]&0xFFFFFF));
 cat(&o,"const int c_ind[16]=int[16](");for(int i=0;i<16;i++)cat(&o,"%d%s",i<ns?(int)(B[0x10+i]&0x1FFFFF):0,i<15?",":");\n");
 cat(&o,"const int c_iss[8]=int[8](%d,%d,%d,%d,%d,%d,%d,%d);\n",(int)(B[0x25]&15),(int)((B[0x25]>>4)&15),(int)((B[0x25]>>8)&15),(int)((B[0x25]>>12)&15),(int)(B[0x26]&15),(int)((B[0x26]>>4)&15),(int)((B[0x26]>>8)&15),(int)((B[0x26]>>12)&15));
 cat(&o,"#define TEV(i) c_tev[i]\n#define SWP(i) c_swp[i]\n#define MISC c_misc\n#define IND(i) c_ind[i]\n#define ISS(i) c_iss[i]\n#define IREF %d\n",(int)(B[0x27]&0xFFFFFF));
 strcpy(o,FSB);return s0;}

/* key for the shader caches: changes whenever any shader text changes */
uint64_t gx_shader_key(void){uint64_t h=1469598103934665603ull;const char*ss[6]={HEAD_GL,HEAD_VK,HEAD_DX,UBDECL,VSB,FSB};
 for(int i=0;i<6;i++)for(const char*p=ss[i];*p;p++){h^=(uint8_t)*p;h*=1099511628211ull;}return h;}
