#pragma once
#include <stdint.h>
#include <stddef.h>

namespace bluetti_detail {
inline uint16_t be16(const uint8_t* p) {
    return (uint16_t(p[0]) << 8) | p[1];
}
inline uint16_t sum16(const uint8_t* p, size_t n) {
    uint16_t s = 0;
    while (n--) s = uint16_t(s + *p++);
    return s;
}
inline uint16_t crc16(const uint8_t* p, size_t n) {
    uint16_t crc = 0xffff;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; ++i)
            crc = (crc & 1) ? uint16_t((crc >> 1) ^ 0xa001) : uint16_t(crc >> 1);
    }
    return crc;
}
inline void makeRead(uint16_t addr, uint16_t count, uint8_t (&p)[8]) {
    p[0]=1; p[1]=3; p[2]=addr>>8; p[3]=addr;
    p[4]=count>>8; p[5]=count;
    const uint16_t crc = crc16(p, 6);
    p[6]=crc; p[7]=crc>>8;
}
// Return 0 for successful FC3, -1 for malformed, or positive Modbus exception.
inline int parseRead(const uint8_t* p, size_t n, uint16_t count, uint16_t* out) {
    if (!p || !out || !count || count > 125 || n < 5 || p[0] != 1) return -1;
    if (crc16(p,n-2) != (uint16_t(p[n-1])<<8 | p[n-2])) return -1;
    if (p[1] == 0x83 && n == 5 && p[2]) return p[2];
    if (p[1] != 3 || p[2] != 2*count || n != size_t(5+2*count)) return -1;
    for (uint16_t i=0;i<count;++i) out[i]=be16(p+3+2*i);
    return 0;
}
inline size_t encryptedSize(uint16_t plain, bool secure) {
    return (secure ? 6u : 2u) + ((size_t(plain)+15u)&~size_t(15u));
}
inline bool validKex(const uint8_t* p, size_t n) {
    return n >= 6 && p[0]==0x2a && p[1]==0x2a &&
        n == size_t(p[3])+6 && sum16(p+2,n-4)==be16(p+n-2);
}
// Some EL300 firmware sends a non-additive trailer on encrypted KEX.
// Only these two narrowly defined messages may proceed to the mandatory
// cryptographic/state checks in the caller despite a checksum mismatch.
enum class KexCheck { Valid, BadStructure, InvalidChecksum, AdvisoryChecksum };
inline KexCheck checkKex(const uint8_t* p, size_t n, bool encrypted, bool peerVerified) {
    if (!p || n<6 || p[0]!=0x2a || p[1]!=0x2a || n!=size_t(p[3])+6)
        return KexCheck::BadStructure;
    if (validKex(p,n)) return KexCheck::Valid;
    if (encrypted && p[2]==4 && p[3]==128)
        return KexCheck::AdvisoryChecksum; // must still verify ECDSA over the peer key + IV
    if (encrypted && peerVerified && p[2]==6 && p[3]==1 && p[4]==0)
        return KexCheck::AdvisoryChecksum; // only after verified peer and cached reply
    return KexCheck::InvalidChecksum;
}
}
