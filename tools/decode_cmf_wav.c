/* Offline counterpart of the engine's BREW CMF decoder; reads CMF on stdin,
 * writes mono PCM WAV on stdout. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/oe/oe_qcelp.h"

static unsigned be16(const uint8_t *p){return (p[0]<<8)|p[1];}
static unsigned be32(const uint8_t *p){return ((unsigned)p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3];}
static int payload(unsigned r){switch(r){case 0:case 14:return 0;case 1:return 3;case 2:case 5:return 7;case 3:return 16;case 4:return 34;default:return -1;}}
static void le16(FILE*f,unsigned v){fputc(v&255,f);fputc((v>>8)&255,f);}
static void le32(FILE*f,unsigned v){le16(f,v&65535);le16(f,v>>16);}
int main(int argc,char**argv){
    FILE *f; long n; uint8_t *b; int p,end,vol=63,count=0,cap=0; int16_t *pcm=NULL; QCELPContext q; float frame[160]; uint8_t pad[64];
    if(argc!=2||(f=fopen(argv[1],"rb"))==NULL)return 2;
    fseek(f,0,SEEK_END);n=ftell(f);rewind(f);if(n<16)return 3;b=malloc(n);if(!b)return 4;
    if(fread(b,1,n,f)!=(size_t)n)return 5;fclose(f);if(memcmp(b,"cmid",4))return 6;
    for(p=8;p+8<=n&&memcmp(b+p,"trac",4);p++);if(p+8>n)return 7;end=p+8+be32(b+p+4);if(end>n)end=(int)n;p+=8;Qcelp_Init(&q);
    while(p+2<=end){unsigned cmd;p++;if(b[p++]!=255){p+=2;continue;}if(p>=end)break;cmd=b[p++];if(cmd==0xdf)break;
        if(cmd>=0xf1&&cmd<=0xf4){unsigned l;if(p+2>end)break;l=be16(b+p);
            if(cmd==0xf1&&l>7&&p+2+(int)l<=end&&be16(b+p+2)==0x44){const uint8_t*qp=b+p+9,*qe=b+p+2+l;while(qp<qe){int z=payload(*qp);int i;if(z<0||qp+1+z>qe)break;memset(pad,0,sizeof(pad));memcpy(pad,qp,1+z);Qcelp_DecodePacket(&q,pad,1+z,frame);if(count+160>cap){cap=cap?cap*2:8192;while(cap<count+160)cap*=2;pcm=realloc(pcm,(size_t)cap*2);if(!pcm)return 8;}for(i=0;i<160;i++){float v=frame[i];if(v>1)v=1;if(v< -1)v=-1;pcm[count++]=(int16_t)(v*32767);}qp+=1+z;}}
            p+=2+l;
        }else{if(cmd==0xe8&&p<end)vol=b[p]&63;p++;}}
    if(vol<63)for(p=0;p<count;p++)pcm[p]=(int16_t)(pcm[p]*vol/63);
    f=stdout;fwrite("RIFF",1,4,f);le32(f,36+count*2);fwrite("WAVEfmt ",1,8,f);le32(f,16);le16(f,1);le16(f,1);le32(f,8000);le32(f,16000);le16(f,2);le16(f,16);fwrite("data",1,4,f);le32(f,count*2);fwrite(pcm,2,count,f);
    free(pcm);free(b);return 0;
}
