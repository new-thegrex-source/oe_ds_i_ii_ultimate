/* Encode the stock id Tech 3 connect datagram for the UDP integration test. */
#include "../src/qcommon/q_shared.h"
#include "../src/qcommon/qcommon.h"
#include <fcntl.h>
int main(int argc,char **argv) {
    byte data[MAX_MSGLEN*2];msg_t msg;size_t n;
    if(argc!=2)return 2;
    n=strlen(argv[1]);if(n>MAX_MSGLEN-5)return 2;
    memset(data,255,4);memcpy(data+4,argv[1],n+1);
    memset(&msg,0,sizeof(msg));msg.data=data;msg.cursize=(int)n+5;
    Huff_Compress(&msg,12);_setmode(_fileno(stdout),_O_BINARY);
    return fwrite(data,1,msg.cursize,stdout)==msg.cursize ? 0 : 3;
}
