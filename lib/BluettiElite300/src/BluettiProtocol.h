/** @file BluettiProtocol.h
 * @brief Modbus and key-exchange framing helpers.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace bluetti_detail {
/**
 * @brief Decode an unsigned big-endian word.
 * @param p Pointer to at least two bytes.
 * @return Host-order 16-bit word.
 */
inline uint16_t be16(const uint8_t* p) {
    return (uint16_t(p[0]) << 8) | p[1];
}
/**
 * @brief Calculate the low 16 bits of the unsigned byte sum.
 * @param p Input bytes.
 * @param n Number of bytes.
 * @return Additive checksum.
 */
inline uint16_t sum16(const uint8_t* p, size_t n) {
    uint16_t s = 0;
    while (n--) s = uint16_t(s + *p++);
    return s;
}
/**
 * @brief Calculate the Modbus RTU CRC-16.
 * @param p Input bytes.
 * @param n Number of bytes.
 * @return CRC using initial value 0xFFFF and polynomial 0xA001.
 */
inline uint16_t crc16(const uint8_t* p, size_t n) {
    uint16_t crc = 0xffff;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; ++i)
            crc = (crc & 1) ? uint16_t((crc >> 1) ^ 0xa001) : uint16_t(crc >> 1);
    }
    return crc;
}
/**
 * @brief Build an eight-byte Modbus function-03 request for slave 1.
 * @param addr First register address.
 * @param count Number of registers.
 * @param p Destination eight-byte request including CRC.
 */
inline void makeRead(uint16_t addr, uint16_t count, uint8_t (&p)[8]) {
    p[0]=1; p[1]=3; p[2]=addr>>8; p[3]=addr;
    p[4]=count>>8; p[5]=count;
    const uint16_t crc = crc16(p, 6);
    p[6]=crc; p[7]=crc>>8;
}
// Return 0 for successful FC3, -1 for malformed, or positive Modbus exception.
/**
 * @brief Validate and decode a Modbus function-03 response.
 * @param p Response bytes.
 * @param n Response length.
 * @param count Expected register count (1–125).
 * @param out Output buffer for count words.
 * @return 0 on success; -1 on malformed response; positive on a valid Modbus exception.
 */
inline int parseRead(const uint8_t* p, size_t n, uint16_t count, uint16_t* out) {
    if (!p || !out || !count || count > 125 || n < 5 || p[0] != 1) return -1;
    if (crc16(p,n-2) != (uint16_t(p[n-1])<<8 | p[n-2])) return -1;
    if (p[1] == 0x83 && n == 5 && p[2]) return p[2];
    if (p[1] != 3 || p[2] != 2*count || n != size_t(5+2*count)) return -1;
    for (uint16_t i=0;i<count;++i) out[i]=be16(p+3+2*i);
    return 0;
}
/**
 * @brief Check the EL300 control allowlist; arbitrary Modbus writes are not supported.
 * @param address Register address.
 * @param value Requested register value.
 * @return True only for AC/DC switches and standard/silent/turbo charge modes.
 */
inline bool validControlWrite(uint16_t address, uint16_t value) {
    return ((address==2011 || address==2012) && value<=1) ||
           (address==2020 && value<=2);
}
/**
 * @brief Build an eight-byte Modbus FC06 write-single-register request.
 * @param address Register address.
 * @param value Register value.
 * @param p Destination request including CRC.
 */
inline void makeWrite(uint16_t address, uint16_t value, uint8_t (&p)[8]) {
    makeRead(address,value,p);
    p[1]=6;
    const uint16_t crc=crc16(p,6);
    p[6]=crc; p[7]=crc>>8;
}
/**
 * @brief Verify the complete FC06 echo or a CRC-checked exception.
 * @param p Received plaintext.
 * @param n Received length.
 * @param address Expected register address.
 * @param value Expected value.
 * @return 0 for an exact echo, positive Modbus exception, -1 for malformed/mismatched response.
 */
inline int parseWrite(const uint8_t* p, size_t n, uint16_t address, uint16_t value) {
    if(!p || (n!=5 && n!=8) || p[0]!=1 ||
       crc16(p,n-2)!=(uint16_t(p[n-1])<<8 | p[n-2])) return -1;
    if(n==5 && p[1]==0x86 && p[2]) return p[2];
    if(n!=8 || p[1]!=6 || be16(p+2)!=address || be16(p+4)!=value) return -1;
    return 0;
}
/**
 * @brief Calculate the AES-padded wire-frame size.
 * @param plain Plaintext length in bytes.
 * @param secure True to include the four-byte session seed.
 * @return Encoded length including header and padded ciphertext.
 */
inline size_t encryptedSize(uint16_t plain, bool secure) {
    return (secure ? 6u : 2u) + ((size_t(plain)+15u)&~size_t(15u));
}
/**
 * @brief Check KEX frame magic, declared size and additive checksum.
 * @param p Frame bytes (non-null when n is at least 6).
 * @param n Frame length.
 * @return True if all structural checks match.
 */
inline bool validKex(const uint8_t* p, size_t n) {
    return n >= 6 && p[0]==0x2a && p[1]==0x2a &&
        n == size_t(p[3])+6 && sum16(p+2,n-4)==be16(p+n-2);
}
// Reject corrupted KEX frames before any cryptographic or state processing.
/**
 * @brief Key-exchange validation result categories.
 */
enum class KexCheck { Valid, BadStructure, InvalidChecksum };
/**
 * @brief Validate a KEX frame and distinguish structure from checksum errors.
 * @param p Frame bytes.
 * @param n Frame length.
 * @return Specific KexCheck result.
 */
inline KexCheck checkKex(const uint8_t* p, size_t n) {
    if (!p || n<6 || p[0]!=0x2a || p[1]!=0x2a || n!=size_t(p[3])+6)
        return KexCheck::BadStructure;
    return validKex(p,n) ? KexCheck::Valid : KexCheck::InvalidChecksum;
}
}
