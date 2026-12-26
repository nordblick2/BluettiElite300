/** @file BluettiElite300.cpp
 * @brief BLE transport, secure session, polling and cryptographic helpers.
 */
#include "BluettiElite300.h"
#include "BluettiProtocol.h"
#include "BluettiCbc.h"
#include <algorithm>
#include <cstring>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <esp_random.h>
#include <mbedtls/version.h>
#include <mbedtls/aes.h>
#include <mbedtls/md5.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ecp.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/platform_util.h>

using namespace bluetti_detail;
namespace {
constexpr uint32_t RetryMs=4000, HandshakeMs=20000, ReadMs=1600, CommandGap=40;
constexpr size_t MaxPlain=256;
const uint8_t BaseKey[] = {0x45,0x9f,0xc5,0x35,0x80,0x89,0x41,0xf1,0x70,0x91,0xe0,0x99,0x3e,0xe3,0xe9,0x3d};
// Publicly documented universal vendor protocol constants, not personal credentials.
const uint8_t SigningKey[] = {
    0x4f,0x19,0xa1,0x6e,0x3e,0x87,0xbd,0xd9,0xbd,0x24,0xd3,0xe5,0x49,0x5b,0x88,0x04,
    0x15,0x11,0x94,0x3c,0xbc,0x8b,0x96,0x9a,0xde,0x96,0x41,0xd0,0xf5,0x6a,0xf3,0x37};
const uint8_t VerifyPoint[] = {
    0x04,0xa7,0x3a,0xbf,0x5d,0x22,0x32,0xc8,0xc1,0xc7,0x2e,0x68,0x30,0x43,0x43,0xc2,
    0x72,0x49,0x5e,0x3a,0x8f,0xd6,0xf3,0x0e,0xa9,0x6d,0xe2,0xf4,0xb3,0xce,0x60,0xb2,
    0x51,0xee,0x21,0xac,0x66,0x7c,0xf8,0xa7,0x1e,0x18,0xb4,0x6b,0x66,0x4e,0xae,0xff,
    0xe3,0xc4,0x89,0xf2,0x4f,0x69,0x5b,0x64,0x11,0xdb,0x7e,0x22,0xcc,0xc8,0x5a,0x85,0x94};
/**
 * @brief Fill a buffer using the ESP32 hardware random source.
 * @param dest Destination byte buffer.
 * @param n Number of bytes to generate.
 * @return Zero, as required by the mbedTLS RNG interface.
 */
int rng(void*, unsigned char* dest, size_t n) { esp_fill_random(dest,n); return 0; }
/**
 * @brief Compute the protocol-required MD5 digest across mbedTLS versions.
 * @param p Input bytes.
 * @param n Number of bytes.
 * @param out Destination of at least 16 bytes.
 * @return mbedTLS status code (zero on success).
 */
int md5(const uint8_t* p,size_t n,uint8_t* out) {
#if MBEDTLS_VERSION_MAJOR >= 3
    return mbedtls_md5(p,n,out);
#else
    return mbedtls_md5_ret(p,n,out);
#endif
}
/**
 * @brief Compute SHA-256 across mbedTLS versions.
 * @param p Input bytes.
 * @param n Number of bytes.
 * @param out Destination of at least 32 bytes.
 * @return mbedTLS status code (zero on success).
 */
int sha256(const uint8_t* p,size_t n,uint8_t* out) {
#if MBEDTLS_VERSION_MAJOR >= 3
    return mbedtls_sha256(p,n,out,0);
#else
    return mbedtls_sha256_ret(p,n,out,0);
#endif
}
/**
 * @brief RAII wrapper for an mbedTLS elliptic-curve group.
 */
struct Group {
    mbedtls_ecp_group v;
    /**
     * @brief Initialise the curve group.
     */
    Group(){mbedtls_ecp_group_init(&v);}
    /**
     * @brief Free the curve group.
     */
    ~Group(){mbedtls_ecp_group_free(&v);}
};
/**
 * @brief RAII wrapper for an mbedTLS elliptic-curve point.
 */
struct Point {
    mbedtls_ecp_point v;
    /**
     * @brief Initialise the curve point.
     */
    Point(){mbedtls_ecp_point_init(&v);}
    /**
     * @brief Free the curve point.
     */
    ~Point(){mbedtls_ecp_point_free(&v);}
};
/**
 * @brief RAII wrapper for an mbedTLS multiprecision integer.
 */
struct Integer {
    mbedtls_mpi v;
    /**
     * @brief Initialise the MPI.
     */
    Integer(){mbedtls_mpi_init(&v);}
    /**
     * @brief Free the MPI.
     */
    ~Integer(){mbedtls_mpi_free(&v);}
};
/**
 * @brief Construct a plaintext key-exchange frame.
 * @param kind Message type.
 * @param p Payload bytes.
 * @param n Payload size in bytes.
 * @return Frame containing magic, type, length, payload and additive checksum.
 */
std::vector<uint8_t> kex(uint8_t kind,const uint8_t* p,uint8_t n) {
    std::vector<uint8_t> b{0x2a,0x2a,kind,n};
    b.insert(b.end(),p,p+n);
    auto s=sum16(b.data()+2,b.size()-2);
    b.push_back(s>>8); b.push_back(s);
    return b;
}
/**
 * @brief Run the native mbedTLS CBC path for self-test comparison.
 * @param enc True for encryption, false for decryption.
 * @param key 16-byte or 32-byte AES key.
 * @param secure Select AES-256 when true, AES-128 otherwise.
 * @param iv 16-byte initialisation vector, updated by CBC.
 * @param in Input bytes.
 * @param n Input size, multiple of 16.
 * @param out Destination buffer.
 * @return True if mbedTLS succeeds.
 */
bool aesNative(bool enc,const uint8_t* key,bool secure,uint8_t* iv,
         const uint8_t* in,size_t n,uint8_t* out) {
    mbedtls_aes_context ctx;
    mbedtls_aes_init(&ctx);
    int rc = enc ? mbedtls_aes_setkey_enc(&ctx,key,secure?256:128)
                 : mbedtls_aes_setkey_dec(&ctx,key,secure?256:128);
    if (!rc) rc=mbedtls_aes_crypt_cbc(&ctx,enc?MBEDTLS_AES_ENCRYPT:MBEDTLS_AES_DECRYPT,n,iv,in,out);
    mbedtls_aes_free(&ctx);
    return rc==0;
}
// Use the standard CBC chain with an aligned, single-block mbedTLS call.
// Avoid multi-block CBC DMA with the unaligned two-/six-byte BLE frame headers.
/**
 * @brief Run AES-CBC with aligned individual AES blocks.
 * @param enc True for encryption, false for decryption.
 * @param key 16-byte or 32-byte AES key.
 * @param secure Select AES-256 when true, AES-128 otherwise.
 * @param iv 16-byte initialisation vector, updated on success.
 * @param in Input bytes; alignment is not required.
 * @param n Input size, nonzero multiple of 16.
 * @param out Destination buffer.
 * @return True if the configured cipher and CBC chaining succeed.
 */
bool aes(bool enc,const uint8_t* key,bool secure,uint8_t* iv,
         const uint8_t* in,size_t n,uint8_t* out) {
    mbedtls_aes_context ctx;
    mbedtls_aes_init(&ctx);
    int rc=enc?mbedtls_aes_setkey_enc(&ctx,key,secure?256:128):
               mbedtls_aes_setkey_dec(&ctx,key,secure?256:128);
    bool ok=rc==0 && cbcBlocks(enc,iv,in,n,out,[&](const uint8_t* block,uint8_t* dst) {
        return mbedtls_aes_crypt_ecb(&ctx,enc?MBEDTLS_AES_ENCRYPT:MBEDTLS_AES_DECRYPT,block,dst);
    });
    mbedtls_aes_free(&ctx);
    return ok;
}
/**
 * @brief Verify a fixed public ECDSA known-answer test.
 * @param negative True to corrupt the hash and exercise rejection.
 * @return mbedTLS verification status, zero for acceptance.
 */
int ecdsaKnownAnswer(bool negative) {
    // Public, fixed, independently generated test vector; no device keys.
    const uint8_t pub[] = {
        0x04,0x6b,0x17,0xd1,0xf2,0xe1,0x2c,0x42,0x47,0xf8,0xbc,0xe6,0xe5,0x63,0xa4,0x40,
        0xf2,0x77,0x03,0x7d,0x81,0x2d,0xeb,0x33,0xa0,0xf4,0xa1,0x39,0x45,0xd8,0x98,0xc2,
        0x96,0x4f,0xe3,0x42,0xe2,0xfe,0x1a,0x7f,0x9b,0x8e,0xe7,0xeb,0x4a,0x7c,0x0f,0x9e,
        0x16,0x2b,0xce,0x33,0x57,0x6b,0x31,0x5e,0xce,0xcb,0xb6,0x40,0x68,0x37,0xbf,0x51,
        0xf5
    };
    const uint8_t expectedHash[] = {
        0x02,0xed,0x6b,0x5d,0xa0,0x1f,0xde,0x23,0xbd,0x5b,0x67,0x15,0x46,0xea,0xed,0xa6,
        0x20,0x21,0x11,0x57,0x06,0x91,0x4e,0x74,0x62,0x4e,0x73,0x2d,0x2b,0xcd,0x2f,0x9a
    };
    const uint8_t signature[] = {
        0x39,0xc8,0x98,0x6d,0x1b,0xcf,0x8f,0xc0,0xc7,0x8e,0x1b,0x51,0xef,0xa1,0x1a,0x7f,
        0xec,0x63,0xc4,0x43,0x6d,0x5f,0x56,0xf5,0xe7,0x2a,0xed,0xe7,0xc8,0x40,0xf4,0x63,
        0xe9,0x94,0xb6,0x6f,0x2e,0x91,0x0b,0x00,0xfe,0xb5,0xc7,0x27,0xd7,0xb8,0x69,0xb7,
        0x45,0xe5,0x39,0xce,0xe6,0x59,0xf6,0xa4,0x3c,0x68,0x17,0x6e,0x13,0x72,0xdd,0x2f
    };
    const uint8_t message[]="Bluetti AES/ECDSA self-test";
    uint8_t hash[32];
    int rc=sha256(message,sizeof(message)-1,hash);
    if(rc || std::memcmp(hash,expectedHash,32)) return rc?rc:-1;
    if(negative) hash[0]^=1;
    Group group; Point q; Integer r,s;
    if((rc=mbedtls_ecp_group_load(&group.v,MBEDTLS_ECP_DP_SECP256R1)) ||
       (rc=mbedtls_ecp_point_read_binary(&group.v,&q.v,pub,sizeof(pub))) ||
       (rc=mbedtls_mpi_read_binary(&r.v,signature,32)) ||
       (rc=mbedtls_mpi_read_binary(&s.v,signature+32,32))) return rc;
    return mbedtls_ecdsa_verify(&group.v,hash,32,&q.v,&r.v,&s.v);
}
}


BluettiElite300::~BluettiElite300(){
    // Never call application code while destroying the reader.
    monitor_.clearLifecycleCallbacks();
    end();
}

void BluettiElite300::trace(const char* fmt, ...) const {
    if (!debug_) return;
    printf("[EL300] ");
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    printf("\n");
    fflush(stdout);
}
void BluettiElite300::tracePrefix(const char* label, const uint8_t* p, size_t length) const {
    if (!debug_) return;
    // At most the first four wire bytes; no key material or full payloads.
    printf("[EL300] %s: len=%u prefix=", label, unsigned(length));
    for (size_t i=0; i<std::min(length,size_t(4)); ++i)
        printf("%02X ", unsigned(p[i]));
    printf("\n");
    fflush(stdout);
}
bool BluettiElite300::rejectKex(const char* why) {
    trace("KEX rejected: %s", why);
    return fail(Error::HandshakeInvalid);
}

bool BluettiElite300::begin(const char* mac,uint32_t pollMs) {
    if(monitor_.dispatching()) return false;
    end();
    disabledOptional_=0; diagnosticIndex_=0;
    mac_=mac?mac:"";
    std::transform(mac_.begin(),mac_.end(),mac_.begin(),[](unsigned char c){return char(std::tolower(c));});
    interval_=std::max(uint32_t(1000),pollMs);
    if (!NimBLEDevice::isInitialized()) NimBLEDevice::init("Elite300Reader");
    NimBLEDevice::setMTU(247);
    trace("NimBLE-Arduino: %s", NimBLEDevice::getVersion());
    const bool aes128=kat::testCbc(aes,false);
    const bool aes256=kat::testCbc(aes,true);
    if(debug_) {
        // Old multi-block path only exercises public test vectors for diagnosis.
        const bool n128=kat::testCbc(aesNative,false);
        const bool n256=kat::testCbc(aesNative,true);
        trace("AES self-test native CBC (unaligned): 128=%s 256=%s",n128?"OK":"FAIL",n256?"OK":"FAIL");
    }
    trace("AES self-test aligned blocks: 128=%s 256=%s",aes128?"OK":"FAIL",aes256?"OK":"FAIL");
    const int verifyOk=ecdsaKnownAnswer(false);
    const int verifyBad=ecdsaKnownAnswer(true);
    trace("ECDSA self-test: valid rc=%d changed hash rc=%d",verifyOk,verifyBad);
    if(!aes128 || !aes256 || verifyOk!=0 || verifyBad==0) return fail(Error::Crypto);
    queue_=xQueueCreate(12,sizeof(Notification));
    if (!queue_) return fail(Error::QueueOverflow);
    started_=true; firstPoll_=true; retrying_=false; error_=Error::None; exception_=0;
    return true;
}
void BluettiElite300::drop() {
    ready_=false; challenged_=false; writer_=nullptr;
    if (client_) {
        if (client_->isConnected()) client_->disconnect();
        NimBLEDevice::deleteClient(client_);
        client_=nullptr;
    }
    if(queue_) xQueueReset(queue_);
    rx_.clear(); cachedReply_.clear(); cachedPeer_.clear();
    mbedtls_platform_zeroize(iv_,sizeof(iv_));
    mbedtls_platform_zeroize(handshakeKey_,sizeof(handshakeKey_));
    mbedtls_platform_zeroize(sessionKey_,sizeof(sessionKey_));
    data_.valid=false;
    monitor_.notifyDisconnected(*this);
}
void BluettiElite300::end() {
    if(monitor_.dispatching()) return;
    started_=false; retrying_=false; firstPoll_=true;
    error_=Error::NotStarted; exception_=0;
    drop();
    if(queue_) {vQueueDelete(queue_);queue_=nullptr;}
    peer_.clear();
    data_=Telemetry{};
}
bool BluettiElite300::fail(Error e) {
    error_=e; trace("Error: %s (challenge=%d ready=%d)",errorText(),int(challenged_),int(ready_));
    lastFailure_=millis(); retrying_=true;
    drop(); return false;
}
bool BluettiElite300::connected() const {
    return ready_ && client_ && client_->isConnected();
}
bool BluettiElite300::fresh(uint32_t maxAgeMs) const {
    return connected() && data_.valid && uint32_t(millis()-data_.updatedMs)<=maxAgeMs;
}
bool BluettiElite300::update() {
    if(monitor_.dispatching()) return false;
    if(!started_) {error_=Error::NotStarted;return false;}
    if (!firstPoll_ && connected() && uint32_t(millis()-lastPoll_)<interval_) return false;
    return pollNow();
}
bool BluettiElite300::pollNow() {
    if(monitor_.dispatching()) return false;
    if(!started_) {error_=Error::NotStarted;return false;}
    if(retrying_ && uint32_t(millis()-lastFailure_)<RetryMs) return false;
    if(!connected()) {
        // Report loss of a previously usable session before trying a new one.
        if(monitor_.sessionActive()) {error_=Error::Disconnected;exception_=0;}
        if(!establish()) return false;
    }
    if(!poll()) {
        // Some optional reads may detect a link loss without calling fail().
        if(monitor_.sessionActive() && !connected()) return fail(Error::Disconnected);
        return false;
    }
    if(!connected()) return fail(Error::Disconnected);
    lastPoll_=millis(); firstPoll_=false; retrying_=false; error_=Error::None;
    monitor_.notify(*this,data_);
    return true;
}
bool BluettiElite300::establish() {
    drop();
    auto scan=NimBLEDevice::getScan();
    scan->setActiveScan(true);
    const auto results=scan->getResults(4000,false);
    NimBLEAddress address;
    size_t matches=0;
    for(int i=0;i<results.getCount();++i) {
        auto d=results.getDevice(i);
        const auto candidate=d->getAddress();
        const auto name=d->getName();
        if ((!mac_.empty() && candidate.toString()==mac_) ||
            (mac_.empty() && name.rfind("EL300",0)==0)) {
            if (!matches || !(candidate==address)) ++matches;
            address=candidate;
        }
    }
    trace("Scan complete: %d devices, %u EL300 matches",results.getCount(),unsigned(matches));
    scan->clearResults();
    if(matches==0) return fail(Error::NoDevice);
    if(matches>1) return fail(Error::MultipleDevices);
    peer_=address.toString();
    client_=NimBLEDevice::createClient();
    if(!client_) return fail(Error::Connect);
    client_->setConnectionParams(24,40,0,400);
    if(!client_->connect(address)) return fail(Error::Connect);
    trace("Connected: MTU=%u, RSSI=%d",unsigned(client_->getMTU()),client_->getRssi());
    auto svc=client_->getService(NimBLEUUID(uint16_t(0xff00)));
    if(!svc) return fail(Error::Gatt);
    writer_=svc->getCharacteristic(NimBLEUUID(uint16_t(0xff02)));
    auto notify=svc->getCharacteristic(NimBLEUUID(uint16_t(0xff01)));
    if(!writer_ || !notify || (!writer_->canWrite() && !writer_->canWriteNoResponse()) ||
       (!notify->canNotify() && !notify->canIndicate())) return fail(Error::Gatt);
    trace("GATT: write=%d writeNoResponse=%d notify=%d indicate=%d", int(writer_->canWrite()),int(writer_->canWriteNoResponse()),int(notify->canNotify()),int(notify->canIndicate()));
    if (!notify->subscribe(notify->canNotify(),
        [this](NimBLERemoteCharacteristic*,uint8_t* bytes,size_t length,bool) {
            Notification packet{};
            if(length && length<=sizeof(packet.bytes)) {
                packet.length=uint16_t(length);
                memcpy(packet.bytes,bytes,length);
            }
            // On overflow drop queued fragments and signal failure, never silently decode partial data.
            if(xQueueSend(queue_,&packet,0)!=pdTRUE) {
                xQueueReset(queue_);
                packet.length=0;
                xQueueSend(queue_,&packet,0);
            }
        })) return fail(Error::Subscribe);
    trace("Subscribed; waiting for V2 challenge");
    if(!handshake()) return false;
    delay(200);
    uint16_t model[6];
    if(!readRegisters(110,6,model)) return false;
    char name[13]{};
    for(size_t i=0;i<6;++i) {name[2*i]=char(model[i]);name[2*i+1]=char(model[i]>>8);}
    if(strncmp(name,"EL300",5)!=0 || (name[5] && name[5]!=' ')) return fail(Error::WrongModel);
    return true;
}
bool BluettiElite300::send(const Bytes& frame) {
    if(frame.empty() || !writer_ || !client_ || !client_->isConnected()) return false;
    const size_t mtu=client_->getMTU();
    const size_t chunk=mtu>3 ? mtu-3 : 20;
    const bool acknowledged=writer_->canWrite();
    if(!ready_) trace("KEX TX: len=%u mtu=%u chunk=%u ack=%d",unsigned(frame.size()),unsigned(mtu),unsigned(chunk),int(acknowledged));
    // Prefer a single ATT write. If the negotiated MTU is small, split by payload size.
    for(size_t i=0;i<frame.size();i+=chunk) {
        const size_t count=std::min(chunk,frame.size()-i);
        if(!writer_->writeValue(frame.data()+i,count,acknowledged)) return false;
        if(!acknowledged) delay(8);
    }
    return true;
}
bool BluettiElite300::nextFrame(Bytes& frame,uint32_t timeoutMs) {
    frame.clear();
    const uint32_t start=millis();
    while(true) {
        if(!client_ || !client_->isConnected()) {error_=Error::Disconnected;return false;}
        if(rx_.size()>=2) {
            size_t needed=0;
            if(!ready_ && rx_[0]==0x2a && rx_[1]==0x2a) {
                if(rx_.size()>=4) needed=size_t(rx_[3])+6;
            } else {
                const auto n=be16(rx_.data());
                if(!challenged_ || !n || n>MaxPlain) {
                    if(!ready_) tracePrefix("Unexpected KEX stream header",rx_.data(),rx_.size());
                    error_=Error::InvalidResponse;return false;
                }
                needed=encryptedSize(n,ready_);
            }
            if(needed && rx_.size()>=needed) {
                frame.assign(rx_.begin(),rx_.begin()+needed);
                rx_.erase(rx_.begin(),rx_.begin()+needed);
                return true;
            }
        }
        const uint32_t elapsed=millis()-start;
        if(elapsed>=timeoutMs) {
            if(!ready_) trace("KEX RX timeout; buffered=%u",unsigned(rx_.size()));
            error_=Error::Timeout;return false;
        }
        Notification packet;
        if(xQueueReceive(queue_,&packet,pdMS_TO_TICKS(std::min(uint32_t(100),timeoutMs-elapsed)))==pdTRUE) {
            if(!packet.length || rx_.size()+packet.length>1024) {error_=Error::QueueOverflow;return false;}
            if(!ready_) tracePrefix("KEX notification",packet.bytes,packet.length);
            rx_.insert(rx_.end(),packet.bytes,packet.bytes+packet.length);
        }
    }
}
BluettiElite300::Bytes BluettiElite300::wrap(const Bytes& p,bool secure) {
    if(p.empty() || p.size()>MaxPlain) return {};
    uint8_t iv[16];
    const size_t head=secure?6:2;
    Bytes wire(encryptedSize(p.size(),secure),0);
    wire[0]=p.size()>>8; wire[1]=p.size();
    if(secure) {
        esp_fill_random(wire.data()+2,4);
        if(md5(wire.data()+2,4,iv)) return {};
    } else memcpy(iv,iv_,16);
    Bytes padded(wire.size()-head,0);
    std::copy(p.begin(),p.end(),padded.begin());
    if(!aes(true,secure?sessionKey_:handshakeKey_,secure,iv,padded.data(),padded.size(),wire.data()+head)) return {};
    return wire;
}
BluettiElite300::Bytes BluettiElite300::unwrap(const Bytes& wire,bool secure) {
    if(wire.size()<2) return {};
    const auto n=be16(wire.data());
    if(!n || n>MaxPlain || wire.size()!=encryptedSize(n,secure)) return {};
    uint8_t iv[16];
    const size_t head=secure?6:2;
    if(secure) {if(md5(wire.data()+2,4,iv)) return {};}
    else memcpy(iv,iv_,16);
    Bytes p(wire.size()-head);
    if(!aes(false,secure?sessionKey_:handshakeKey_,secure,iv,wire.data()+head,p.size(),p.data())) return {};
    p.resize(n);
    return p;
}
bool BluettiElite300::makeKeyReply(const uint8_t* payload) {
    // Repeated key requests must get the same ephemeral reply. Even a repeat
    // must pass ECDSA verification before the cached reply is sent.
    const bool repeated=cachedPeer_.size()==64 &&
        std::equal(cachedPeer_.begin(),cachedPeer_.end(),payload);
    if(!cachedPeer_.empty() && !repeated) return rejectKex("peer key changed unexpectedly");
    trace("KEX verifying peer signature");
    Group group; Point verify,peer,local; Integer d,r,s,signKey,z;
    uint8_t signedData[80], hash[32], peerPoint[65], localPoint[65], response[128];
    size_t actual=0;
    memcpy(signedData,payload,64); memcpy(signedData+64,iv_,16);
    if(sha256(signedData,sizeof(signedData),hash) ||
       mbedtls_ecp_group_load(&group.v,MBEDTLS_ECP_DP_SECP256R1) ||
       mbedtls_ecp_point_read_binary(&group.v,&verify.v,VerifyPoint,sizeof(VerifyPoint)))
        return fail(Error::Crypto);
    // A few firmwares right-pad a shortened r or s to fit 64 bytes.
    const int splits[][3]={{32,32,32},{31,31,32},{32,32,31},{31,31,31}};
    bool verified=false;
    for(size_t i=0;i<4;++i) {
        if(i && payload[127]!=0) break;
        if(i==3 && payload[126]!=0) continue;
        int rc=mbedtls_mpi_read_binary(&r.v,payload+64,splits[i][0]);
        if(!rc) rc=mbedtls_mpi_read_binary(&s.v,payload+64+splits[i][1],splits[i][2]);
        if(!rc) rc=mbedtls_ecdsa_verify(&group.v,hash,32,&verify.v,&r.v,&s.v);
        if(!rc) {verified=true;break;}
        trace("KEX signature split %u/%u: mbedTLS rc=%d",
              unsigned(splits[i][0]),unsigned(splits[i][2]),rc);
    }
    if(!verified) { trace("KEX peer signature verification failed"); return fail(Error::Crypto); }
    trace("KEX peer signature OK");
    if(repeated) {
        trace("KEX repeated peer public key; reusing reply");
        if(!send(cachedReply_)) return fail(Error::Write);
        return true;
    }
    peerPoint[0]=4;memcpy(peerPoint+1,payload,64);
    if(mbedtls_ecp_point_read_binary(&group.v,&peer.v,peerPoint,sizeof(peerPoint)) ||
       mbedtls_ecp_check_pubkey(&group.v,&peer.v) ||
       mbedtls_ecp_gen_keypair(&group.v,&d.v,&local.v,rng,nullptr) ||
       mbedtls_ecp_point_write_binary(&group.v,&local.v,MBEDTLS_ECP_PF_UNCOMPRESSED,&actual,localPoint,sizeof(localPoint)) ||
       actual!=65) return fail(Error::Crypto);
    memcpy(response,localPoint+1,64);
    memcpy(signedData,response,64); memcpy(signedData+64,iv_,16);
    if(sha256(signedData,sizeof(signedData),hash) ||
       mbedtls_mpi_read_binary(&signKey.v,SigningKey,sizeof(SigningKey)) ||
       mbedtls_ecdsa_sign(&group.v,&r.v,&s.v,&signKey.v,hash,32,rng,nullptr) ||
       mbedtls_mpi_write_binary(&r.v,response+64,32) ||
       mbedtls_mpi_write_binary(&s.v,response+96,32) ||
       mbedtls_ecdh_compute_shared(&group.v,&z.v,&peer.v,&d.v,rng,nullptr) ||
       mbedtls_mpi_write_binary(&z.v,sessionKey_,sizeof(sessionKey_))) return fail(Error::Crypto);
    cachedReply_=wrap(kex(5,response,128),false);
    cachedPeer_.assign(payload,payload+64);
    if(cachedReply_.empty()) return fail(Error::Crypto);
    if(!send(cachedReply_)) return fail(Error::Write);
    trace("KEX public key reply sent");
    return true;
}
bool BluettiElite300::handleKex(const Bytes& p) {
    if(p.size()<6 || p[0]!=0x2a || p[1]!=0x2a) {
        trace("KEX decoded frame: len=%u, missing magic",unsigned(p.size()));
        return rejectKex("short message or wrong magic");
    }
    const size_t actual=p.size()-6;
    const auto computed=sum16(p.data()+2,p.size()-4);
    const auto received=be16(p.data()+p.size()-2);
    trace("KEX decoded: type=%02X declared=%u actual=%u checksum=%04X expected=%04X",
          unsigned(p[2]),unsigned(p[3]),unsigned(actual),unsigned(received),unsigned(computed));
    const auto check=checkKex(p.data(),p.size());
    if(check==KexCheck::BadStructure) return rejectKex("KEX body length mismatch");
    if(check==KexCheck::InvalidChecksum) return rejectKex("KEX checksum mismatch");

    const uint8_t* payload=p.data()+4;
    switch(p[2]) {
    case 1: {
        if(actual!=4) return rejectKex("challenge must contain four bytes");
        if(!challenged_ || memcmp(nonce_,payload,4)) {
            memcpy(nonce_,payload,4);
            uint8_t reverse[4]={payload[3],payload[2],payload[1],payload[0]};
            if(md5(reverse,4,iv_)) return fail(Error::Crypto);
            for(size_t i=0;i<16;++i) handshakeKey_[i]=iv_[i]^BaseKey[i];
            cachedPeer_.clear();cachedReply_.clear();challenged_=true;
        } else trace("KEX repeated challenge");
        if(!send(kex(2,iv_+8,4))) return fail(Error::Write);
        trace("KEX challenge reply sent");
        return true;
    }
    case 3:
        if(!challenged_) return rejectKex("challenge ack before challenge");
        if(actual) trace("KEX challenge ack status=%02X",unsigned(payload[0]));
        else trace("KEX challenge ack (no payload)");
        return true;
    case 4:
        if(!challenged_ || actual!=128) return rejectKex("unexpected peer key or payload length");
        return makeKeyReply(payload);
    case 6:
        if(actual==1) trace("KEX key acceptance status=%02X",unsigned(payload[0]));
        if(cachedReply_.empty() || actual!=1 || payload[0]) return rejectKex("public key not accepted or invalid confirmation");
        ready_=true;
        trace("KEX secure session ready");
        return true;
    default: return rejectKex("unknown message type");
    }
}
bool BluettiElite300::handshake() {
    const uint32_t start=millis();
    while(!ready_) {
        const uint32_t elapsed=millis()-start;
        if(elapsed>=HandshakeMs) return fail(Error::HandshakeTimeout);
        Bytes wire;
        if(!nextFrame(wire,HandshakeMs-elapsed))
            return fail(error_==Error::Timeout?Error::HandshakeTimeout:error_);
        const bool plain=wire.size()>=2 && wire[0]==0x2a && wire[1]==0x2a;
        trace("KEX RX frame: %s len=%u",plain?"plain":"encrypted",unsigned(wire.size()));
        Bytes p=plain?wire:unwrap(wire,false);
        if(!plain && p.empty()) return rejectKex("AES frame decryption failed");
        // Only initial challenge / acknowledgement may be cleartext.
        if(plain && p.size()>=3 && p[2]!=1 && p[2]!=3) {
            trace("KEX unexpected cleartext type=%02X",unsigned(p[2]));
            return rejectKex("unexpected cleartext message after challenge");
        }
        if(!handleKex(p)) return false;
    }
    trace("KEX complete after %lu ms",(unsigned long)(millis()-start));
    return true;
}
bool BluettiElite300::setAcOutput(bool enabled) {
    return writeControl(2011,enabled?1:0);
}
bool BluettiElite300::setDcOutput(bool enabled) {
    return writeControl(2012,enabled?1:0);
}
bool BluettiElite300::setChargeMode(ChargeMode mode) {
    return writeControl(2020,static_cast<uint16_t>(mode));
}
bool BluettiElite300::writeControl(uint16_t address,uint16_t value) {
    // A callback must never initiate nested transport I/O.
    if(monitor_.dispatching()) return false;
    exception_=0;
    if(!controlEnabled_) {error_=Error::ControlDisabled;return false;}
    if(!validControlWrite(address,value)) {error_=Error::InvalidValue;return false;}
    if(!started_) {error_=Error::NotStarted;return false;}
    if(!connected() || !monitor_.sessionActive()) {
        error_=Error::Disconnected;return false;
    }
    // A lost response can mean the write was applied. Never blindly resend it.
    // Invalidate the previous snapshot and ensure the next update polls immediately.
    firstPoll_=true;
    data_.valid=false;
    delay(CommandGap);
    uint8_t command[8];
    makeWrite(address,value,command);
    auto wire=wrap(Bytes(command,command+8),true);
    if(wire.empty()) return fail(Error::Crypto);
    if(!send(wire)) return fail(Error::Write);
    Bytes reply;
    if(!nextFrame(reply,ReadMs)) return fail(error_);
    auto plain=unwrap(reply,true);
    int status=parseWrite(plain.data(),plain.size(),address,value);
    if(status>0) {
        exception_=uint8_t(status);error_=Error::ModbusException;return false;
    }
    if(status<0) return fail(Error::InvalidResponse);
    // Community captures show a roughly 400 ms commit lag after the write echo.
    // Retry only reads, not writes, for a bounded settling window.
    delay(500);
    for(unsigned attempt=0;attempt<4;++attempt) {
        uint16_t actual=0;
        if(!readRegistersImpl(address,1,&actual,true)) return false;
        if(actual==value) {
            // A successful explicit mode readback can re-enable a previously
            // rejected optional mode poll, e.g. after device permissions change.
            if(address==2020) disabledOptional_ &= uint16_t(~(1u<<11));
            error_=Error::None;
            return true;
        }
        if(attempt<3) delay(200);
    }
    error_=Error::ControlNotConfirmed;
    return false;
}
bool BluettiElite300::readRegisters(uint16_t address,uint16_t count,uint16_t* out) {
    if(monitor_.dispatching()) return false;
    return readRegistersImpl(address,count,out,false);
}
bool BluettiElite300::readRegistersImpl(uint16_t address,uint16_t count,uint16_t* out,bool optional) {
    if(!out || !count || count>60 || uint32_t(address)+count>65536) {
        error_=Error::InvalidValue; return false;
    }
    if(!connected()) return fail(started_?Error::Disconnected:Error::NotStarted);
    exception_=0;
    delay(CommandGap);
    uint8_t command[8];
    makeRead(address,count,command);
    auto wire=wrap(Bytes(command,command+8),true);
    if(wire.empty()) return fail(Error::Crypto);
    if(!send(wire)) return fail(Error::Write);
    Bytes reply;
    if(!nextFrame(reply,ReadMs)) return fail(error_);
    auto plain=unwrap(reply,true);
    int status=parseRead(plain.data(),plain.size(),count,out);
    if(status>0) {
        exception_=uint8_t(status);
        // A CRC-checked exception is a complete reply; optional blocks can be skipped
        // without invalidating the established encrypted transport.
        if(optional) {error_=Error::ModbusException;return false;}
        return fail(Error::ModbusException);
    }
    if(status<0) return fail(Error::InvalidResponse);
    error_=Error::None;
    return true;
}
bool BluettiElite300::readOptional(uint8_t group,uint16_t address,uint16_t count,uint16_t* out) {
    const uint16_t bit=uint16_t(1u<<group);
    if(disabledOptional_ & bit) return false;
    if(readRegistersImpl(address,count,out,true)) return true;
    // Do not repeatedly probe a block that this firmware rejects or ignores.
    // Transport failures still use the existing reconnect/resynchronization path.
    disabledOptional_ |= bit;
    trace("Optional registers %u..%u disabled until begin(): %s (exception=%02X)",
          unsigned(address),unsigned(address+count-1),errorText(),unsigned(exception_));
    if(connected()) {error_=Error::None;exception_=0;}
    return false;
}
bool BluettiElite300::poll() {
    Telemetry next;
    uint16_t powers[8], switches[2];
    if(!readRegisters(102,1,&next.soc) ||
       !readRegisters(140,8,powers) ||
       !readRegisters(2011,2,switches)) return false;
    if(next.soc>100 || switches[0]>1 || switches[1]>1 ||
       powers[0]==65535 || powers[2]==65535 || powers[4]==65535 || powers[6]==65535)
        return fail(Error::InvalidValue);
    next.dcOutputW=powers[0]; next.acOutputW=powers[2];
    next.dcInputW=powers[4]; next.acInputW=powers[6];
    next.acOn=switches[0]!=0; next.dcOn=switches[1]!=0;
    // Keep the original three required reads unchanged. Extra blocks are independent.
    uint16_t times[3], energy[12], acIn[2], acOut[2], frequency;
    next.homeRaw.valid=readOptional(5,100,10,next.homeRaw.words);
    if(next.homeRaw.valid) next.decodeHome(next.homeRaw.words);
    else if(connected() && readOptional(0,103,3,times)) next.decodeTime(times);
    if(!connected()) return false;
    if(readOptional(1,150,12,energy)) next.decodeEnergyAndStatus(energy);
    if(!connected()) return false;
    if(readOptional(2,1314,2,acIn)) {
        next.acInputVoltageV=Telemetry::scaledReading(acIn[0],10.0f); next.acInputCurrentA=Telemetry::scaledReading(acIn[1],10.0f);
    }
    if(!connected()) return false;
    if(readOptional(3,1431,2,acOut)) {
        next.acOutputVoltageV=Telemetry::scaledReading(acOut[0],10.0f); next.acOutputCurrentA=Telemetry::scaledReading(acOut[1],10.0f);
    }
    if(!connected()) return false;
    if(readOptional(4,1500,1,&frequency)) next.acOutputFrequencyHz=Telemetry::scaledReading(frequency,10.0f);
    if(!connected()) return false;

    // The pack and sub-pack blocks were successfully read on the EL300 in
    // idle/load and grid-charging captures. Keep the existing raw words too.
    next.packRaw.valid=readOptional(6,6000,13,next.packRaw.words);
    if(next.packRaw.valid) next.decodePack(next.packRaw.words);
    if(!connected()) return false;
    next.subPackRaw.valid=readOptional(9,6300,16,next.subPackRaw.words);
    if(next.subPackRaw.valid) next.decodeSubPack(next.subPackRaw.words);
    if(!connected()) return false;

    // A rejected optional charge-mode read does not disable telemetry.
    uint16_t chargeMode;
    if(readOptional(11,2020,1,&chargeMode)) next.chargeMode=Telemetry::decodeChargeMode(chargeMode);
    if(!connected()) return false;

    // Rotate the remaining experimental blocks. Do not assign guessed units.
    if(rawDiagnostics_) {
        switch(diagnosticIndex_) {
        case 0: next.dcInputRaw.valid=readOptional(7,1213,2,next.dcInputRaw.words);break;
        case 1: next.faultRaw.valid=readOptional(8,3000,10,next.faultRaw.words);break;
        case 2: next.dcOutputRaw.valid=readOptional(10,1400,20,next.dcOutputRaw.words);break;
        }
        diagnosticIndex_=uint8_t((diagnosticIndex_+1)%3);
        if(!connected()) return false;
    }
    next.updatedMs=millis();next.valid=true;data_=next;
    return true;
}
const char* BluettiElite300::errorText() const {
    switch(error_) {
    case Error::None:return "OK";
    case Error::NotStarted:return "begin() not called";
    case Error::NoDevice:return "EL300 not found";
    case Error::MultipleDevices:return "Multiple EL300 devices; specify MAC";
    case Error::Connect:return "BLE connect failed";
    case Error::Gatt:return "FF00/FF01/FF02 unavailable";
    case Error::Subscribe:return "Notification subscription failed";
    case Error::HandshakeTimeout:return "V2 handshake timeout";
    case Error::HandshakeInvalid:return "Invalid V2 handshake";
    case Error::Crypto:return "Crypto/signature verification failed";
    case Error::WrongModel:return "Connected device is not EL300";
    case Error::Disconnected:return "Disconnected";
    case Error::Write:return "BLE write failed";
    case Error::Timeout:return "BLE response timeout";
    case Error::InvalidResponse:return "Invalid Modbus or encrypted frame";
    case Error::ModbusException:return "Modbus exception";
    case Error::InvalidValue:return "Invalid argument or telemetry value";
    case Error::QueueOverflow:return "BLE notification queue overflow";
    case Error::ControlDisabled:return "Control commands disabled";
    case Error::ControlNotConfirmed:return "Control state not confirmed by readback";
    }
    return "Unknown error";
}
