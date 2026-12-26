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
    // FC06 write/echo and permission allowlist (no hardware writes).
    uint8_t write[8]; makeWrite(2011,1,write);
    const uint8_t writeExpected[]={1,6,0x07,0xdb,0,1,0x39,0x45};
    assert(memcmp(write,writeExpected,8)==0);
    assert(parseWrite(write,8,2011,1)==0);
    assert(parseWrite(write,8,2012,1)==-1 && parseWrite(write,8,2011,0)==-1);
    assert(parseWrite(write,7,2011,1)==-1 && parseWrite(nullptr,8,2011,1)==-1);
    write[7]^=1; assert(parseWrite(write,8,2011,1)==-1);
    makeWrite(2020,2,write); assert(parseWrite(write,8,2020,2)==0);
    write[0]=2; finish(write,8); assert(parseWrite(write,8,2020,2)==-1);
    uint8_t writeEx[]={1,0x86,3,0,0}; finish(writeEx,5);
    assert(parseWrite(writeEx,5,2011,1)==3);
    writeEx[1]=0x83; finish(writeEx,5); assert(parseWrite(writeEx,5,2011,1)==-1);
    assert(validControlWrite(2011,0) && validControlWrite(2012,1));
    assert(validControlWrite(2020,0) && validControlWrite(2020,1) && validControlWrite(2020,2));
    assert(!validControlWrite(2011,2) && !validControlWrite(2020,4) &&
           !validControlWrite(2020,65535) && !validControlWrite(2013,1));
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
    // A corrupted peer frame must fail even with correct magic, type and length.
    uint8_t peer[134]={0x2a,0x2a,0x04,0x80};
    peer[132]=0xe3; peer[133]=0x29;
    assert(checkKex(peer,sizeof(peer))==KexCheck::InvalidChecksum);
    assert(checkKex(peer,sizeof(peer)-1)==KexCheck::BadStructure);
    assert(checkKex(k,sizeof(k))==KexCheck::InvalidChecksum);
    peer[132]=0; peer[133]=0x84;
    assert(checkKex(peer,sizeof(peer))==KexCheck::Valid);
    peer[70]^=1;
    assert(checkKex(peer,sizeof(peer))==KexCheck::InvalidChecksum);
    uint8_t confirm[]={0x2a,0x2a,6,1,0,0xff,0xff};
    assert(checkKex(confirm,sizeof(confirm))==KexCheck::InvalidChecksum);
    confirm[5]=0; confirm[6]=7;
    assert(checkKex(confirm,sizeof(confirm))==KexCheck::Valid);
    assert(checkKex(nullptr,0)==KexCheck::BadStructure);
    assert(encryptedSize(8,true)==22);
    assert(encryptedSize(134,false)==146);
    assert(encryptedSize(16,true)==22);
    assert(encryptedSize(17,true)==38);
    puts("CRC, FC3/FC6, exception, checksum, AES frame sizes: OK");
}
