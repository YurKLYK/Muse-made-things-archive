#include "../include/yp3ff7.h"
#include <string.h>
static int clampi(int v,int lo,int hi){return v<lo?lo:v>hi?hi:v;}
static int soft_clip(int v){int a=v<0?-v:v;if(a<=24576)return v;v=v<0?-24576-(a-24576)/4:24576+(a-24576)/4;return clampi(v,-30000,30000);}
static int quantize(int v,int bits){int shift=16-bits;int step=1<<shift;int q=(v+(v>=0?step/2:-step/2))>>shift;return clampi(q<<shift,-32768,32767);}
static uint32_t noise_next(Yp3Dsp *d){d->noise_state^=d->noise_state<<13;d->noise_state^=d->noise_state>>17;d->noise_state^=d->noise_state<<5;return d->noise_state;}
const char *yp3_sound_mode_name(Yp3SoundMode m){static const char *n[]={"NORMAL","8-BIT","16-BIT","PS1","AM RADIO","FM RADIO","CASSETTE","REGALIA"};return n[clampi((int)m,0,7)];}
void yp3_dsp_init(Yp3Dsp *d){memset(d,0,sizeof(*d));d->mode=YP3_SOUND_NORMAL;d->previous_mode=YP3_SOUND_NORMAL;d->intensity=70;d->noise_state=0x6801cafeu;}
void yp3_dsp_set_mode(Yp3Dsp *d,Yp3SoundMode m,int intensity){if(m!=d->mode){d->previous_mode=d->mode;d->mode=m;d->crossfade=256;}d->intensity=clampi(intensity,0,100);}
static void process_frame(Yp3Dsp *d,Yp3SoundMode mode,int *l,int *r){
 int k=d->intensity;int mono=(*l+*r)/2;
 switch(mode){
 case YP3_SOUND_8BIT:{int hold=2+k/18;if((d->frame_counter%hold)==0){d->hold_l=quantize(*l,8-k/25);d->hold_r=quantize(*r,8-k/25);}*l=d->hold_l;*r=d->hold_r;break;}
 case YP3_SOUND_16BIT:{int hold=1+k/50;if((d->frame_counter%hold)==0){d->hold_l=quantize(*l,12);d->hold_r=quantize(*r,12);}*l=d->hold_l;*r=d->hold_r;break;}
 case YP3_SOUND_PS1:{int hold=2+k/35;if((d->frame_counter%hold)==0){d->hold_l=quantize(*l,10);d->hold_r=quantize(*r,10);}d->low_l+=(d->hold_l-d->low_l)/3;d->low_r+=(d->hold_r-d->low_r)/3;*l=d->low_l;*r=d->low_r;break;}
 case YP3_SOUND_AM:{int hp=mono-d->low_l;d->low_l+=(mono-d->low_l)/24;d->low_r+=(hp-d->low_r)/3;mono=d->low_r+((int)(noise_next(d)>>24)-128)*k/18;*l=mono;*r=mono;break;}
 case YP3_SOUND_FM:{d->low_l+=(*l-d->low_l)/2;d->low_r+=(*r-d->low_r)/2;*l=soft_clip(d->low_l*5/4);*r=soft_clip(d->low_r*5/4);break;}
 case YP3_SOUND_CASSETTE:{int idx=d->delay_index;int wow=(int)((d->frame_counter>>8)&31)-16;int read=(idx+128+wow)&255;int dl=d->delay_l[read],dr=d->delay_r[read];d->delay_l[idx]=*l;d->delay_r[idx]=*r;d->delay_index=(idx+1)&255;d->low_l+=(dl-d->low_l)/3;d->low_r+=(dr-d->low_r)/3;*l=d->low_l+((int)(noise_next(d)>>25)-64)*k/35;*r=d->low_r+((int)(noise_next(d)>>25)-64)*k/35;break;}
 case YP3_SOUND_REGALIA:{int side=(*l-*r)/5;d->low_l+=(*l-d->low_l)/4;d->low_r+=(*r-d->low_r)/4;*l=soft_clip((mono+side+d->low_l)/2*6/5);*r=soft_clip((mono-side+d->low_r)/2*6/5);break;}
 default:break;}
 *l=soft_clip(*l);*r=soft_clip(*r);}
YP3_HOT void yp3_dsp_process(Yp3Dsp *d,int16_t *pcm,int frames,int channels){
 int i;if(!d||!pcm||frames<=0||channels<=0)return;
 for(i=0;i<frames;i++){int l=pcm[i*channels],r=channels>1?pcm[i*channels+1]:l;int ol=l,or=r;
  process_frame(d,d->mode,&l,&r);
  if(d->crossfade>0){int pl=ol,pr=or;int w=d->crossfade;process_frame(d,d->previous_mode,&pl,&pr);l=(l*(256-w)+pl*w)/256;r=(r*(256-w)+pr*w)/256;d->crossfade--;}
  pcm[i*channels]=(int16_t)soft_clip(l);if(channels>1)pcm[i*channels+1]=(int16_t)soft_clip(r);d->frame_counter++;d->processed_frames++;}}
