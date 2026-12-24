#include "../lib/BluettiElite300/src/BluettiProtocol.h"
#include <cassert>
#include <cstring>
#include <cstdio>
using namespace bluetti_detail;
static void finish(uint8_t* b, size_t n) {
    auto crc = crc16(b,n-2); b[n-2]=crc; b[n-1]=crc>>8;
}
int main() {
    const uint8_t test[] = "123456789";
    assert(crc16(test,9)==0x4b37);
    uint8_t req[8]; makeRead(102,1,req);
    const uint8_t expected[] = {1,3,0,102,0,1,0x64,0x15};
    // Verify against externally known CRC vector and an independent precomputed FC3 frame.
    assert(memcmp(req,expected,8)==0);
    uint8_t response[] = {1,3,2,0,89,0,0};
    finish(response,sizeof(response));
    uint16_t result=0;
    assert(parseRead(response,sizeof(response),1,&result)==0 && result==89);
    response[4]^=1; assert(parseRead(response,sizeof(response),1,&result)==-1 && result==89);
    response[4]^=1;
    assert(parseRead(response,sizeof(response)-1,1,&result)==-1);
    assert(parseRead(response,sizeof(response),2,&result)==-1);
    uint8_t ex[]={1,0x83,2,0,0}; finish(ex,sizeof(ex));
    assert(parseRead(ex,sizeof(ex),1,&result)==2);
    uint8_t k[]={0x2a,0x2a,1,4,0x11,0x22,0x33,0x44,0,0xaf};
    assert(validKex(k,sizeof(k)));
    k[5]^=1; assert(!validKex(k,sizeof(k)));
    // Documented real challenge from the encrypted-BLE issue #120 in
    // Patrick762/hassio-bluetti-bt (AC180); same V2 framing.
    const uint8_t sample[]={0x2a,0x2a,0x01,0x04,0x84,0x69,0x0f,0x5a,0x01,0x5b};
    assert(validKex(sample,sizeof(sample)));
    const uint8_t ack[]={0x2a,0x2a,0x03,0x01,0x00,0x00,0x04};
    assert(validKex(ack,sizeof(ack)));
    assert(!validKex(ack,sizeof(ack)-1));
    // Reproduce the observed EL300 trailer condition without any live key:
    // correct type/length, but a 16-bit trailer that does not match the sum.
    // This is NOT a valid signature; production still rejects it at ECDSA.
    uint8_t peer[134]={0x2a,0x2a,0x04,0x80};
    peer[132]=0xe3; peer[133]=0x29;
    assert(!validKex(peer,sizeof(peer)));
    assert(checkKex(peer,sizeof(peer),true,false)==KexCheck::AdvisoryChecksum);
    assert(checkKex(peer,sizeof(peer),false,false)==KexCheck::InvalidChecksum);
    assert(checkKex(peer,sizeof(peer)-1,true,false)==KexCheck::BadStructure);
    assert(checkKex(k,sizeof(k),false,false)==KexCheck::InvalidChecksum);
    uint8_t confirm[]={0x2a,0x2a,6,1,0,0xff,0xff};
    assert(checkKex(confirm,sizeof(confirm),true,false)==KexCheck::InvalidChecksum);
    assert(checkKex(confirm,sizeof(confirm),true,true)==KexCheck::AdvisoryChecksum);
    assert(checkKex(confirm,sizeof(confirm),false,true)==KexCheck::InvalidChecksum);
    confirm[4]=1;
    assert(checkKex(confirm,sizeof(confirm),true,true)==KexCheck::InvalidChecksum);
    assert(encryptedSize(8,true)==22);
    assert(encryptedSize(134,false)==146);
    assert(encryptedSize(16,true)==22);
    assert(encryptedSize(17,true)==38);
    puts("CRC, FC3, exception, checksum, AES frame sizes: OK");
}
