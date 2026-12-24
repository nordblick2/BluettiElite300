#include "../lib/BluettiElite300/src/BluettiCbc.h"
#include <openssl/evp.h>
#include <cassert>
#include <cstdio>
using namespace bluetti_detail;

static bool aes(bool encrypt, const uint8_t* key, bool secure, uint8_t* iv,
                const uint8_t* in, size_t n, uint8_t* out) {
    EVP_CIPHER_CTX* ctx=EVP_CIPHER_CTX_new();
    if(!ctx) return false;
    bool ok=EVP_CipherInit_ex(ctx,secure?EVP_aes_256_ecb():EVP_aes_128_ecb(),
                             nullptr,key,nullptr,encrypt?1:0)==1 &&
        EVP_CIPHER_CTX_set_padding(ctx,0)==1;
    if(ok) ok=cbcBlocks(encrypt,iv,in,n,out,[&](const uint8_t* block,uint8_t* dst) {
        int count=0;
        return EVP_CipherUpdate(ctx,dst,&count,block,16)==1 && count==16?0:1;
    });
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}
int main() {
    assert(kat::testCbc(aes,false));
    assert(kat::testCbc(aes,true));
    uint8_t iv[16]{}, in[17]{}, out[17]{};
    assert(!aes(false,kat::Key128,false,iv,in,sizeof(in),out));
    puts("AES-CBC 128/256 NIST vectors with unaligned wire buffers: OK");
}
