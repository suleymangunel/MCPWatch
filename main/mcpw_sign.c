// See mcpw_sign.h. On the watch the SHA-256 comes from mbedTLS; for the host test
// (-DMCPW_HOST_TEST) a small SHA-256 (FIPS 180-4) is built in.
#include "mcpw_sign.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#ifndef MCPW_HOST_TEST
#include "mbedtls/md.h"
#include "psa/crypto.h"

// SHA-256 of up to three parts (mbedTLS 4 keeps its streaming HMAC functions private)
/* In 64-byte pieces through a buffer on the stack (internal RAM), never one long update (2026-12-12): a longer
 * update goes to the SHA hardware by DMA, and with the input in PSRAM (request bodies, queue answers) that gave a
 * wrong hash - every signed request over ~330 bytes was refused (401), and long queue answers looked unsigned now
 * and then. 64 bytes at a time runs in the hardware's block mode. */
static int md_update_pieces(mbedtls_md_context_t *ctx, const void *p, size_t n)
{
    uint8_t piece[64];
    for (size_t at = 0; at < n; at += sizeof(piece)) {
        size_t k = n - at < sizeof(piece) ? n - at : sizeof(piece);
        memcpy(piece, (const uint8_t *)p + at, k);
        int r = mbedtls_md_update(ctx, piece, k);
        if (r) return r;
    }
    return 0;
}

static bool sha256_parts(const void *a, size_t al, const void *b, size_t bl, const void *c, size_t cl,
                         uint8_t out[32])
{
    psa_crypto_init();  // mbedTLS 4: hashes run through PSA; does nothing after the first call
    mbedtls_md_context_t ctx;
    mbedtls_md_init(&ctx);
    bool ok = mbedtls_md_setup(&ctx, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0) == 0 &&
              mbedtls_md_starts(&ctx) == 0 && md_update_pieces(&ctx, a, al) == 0 &&
              (!bl || md_update_pieces(&ctx, b, bl) == 0) && (!cl || md_update_pieces(&ctx, c, cl) == 0) &&
              mbedtls_md_finish(&ctx, out) == 0;
    mbedtls_md_free(&ctx);
    return ok;
}

#else  // host test: plain SHA-256

typedef struct {
    uint32_t h[8];
    uint8_t buf[64];
    size_t used;
    uint64_t bits;
} sha256_t;

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_block(sha256_t *s, const uint8_t *p)
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | p[4 * i + 1] << 16 | p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha256_init(sha256_t *s)
{
    static const uint32_t H0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, H0, sizeof(H0));
    s->used = 0;
    s->bits = 0;
}

static void sha256_update(sha256_t *s, const void *data, size_t n)
{
    const uint8_t *p = data;
    s->bits += (uint64_t)n * 8;
    while (n--) {
        s->buf[s->used++] = *p++;
        if (s->used == 64) {
            sha256_block(s, s->buf);
            s->used = 0;
        }
    }
}

static void sha256_final(sha256_t *s, uint8_t out[32])
{
    uint64_t bits = s->bits;
    uint8_t pad = 0x80, zero = 0;
    sha256_update(s, &pad, 1);
    while (s->used != 56) sha256_update(s, &zero, 1);
    uint8_t len[8];
    for (int i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha256_update(s, len, 8);
    for (int i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t)(s->h[i] >> 24); out[4 * i + 1] = (uint8_t)(s->h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(s->h[i] >> 8); out[4 * i + 3] = (uint8_t)s->h[i];
    }
}

static bool sha256_parts(const void *a, size_t al, const void *b, size_t bl, const void *c, size_t cl,
                         uint8_t out[32])
{
    sha256_t s;
    sha256_init(&s);
    sha256_update(&s, a, al);
    if (bl) sha256_update(&s, b, bl);
    if (cl) sha256_update(&s, c, cl);
    sha256_final(&s, out);
    return true;
}

// for the test's known-answer check of the built-in SHA-256
bool mcpw_sha256_for_test(const void *data, size_t n, uint8_t out[32]) { return sha256_parts(data, n, NULL, 0, NULL, 0, out); }

#endif

// HMAC (RFC 2104); the key (the token) is shorter than a block
bool mcpw_hmac(const char *key, const void *head, size_t hl, const char *body, uint8_t out[32])
{
    size_t kl = strlen(key);
    if (kl > 64) return false;
    uint8_t ipad[64], opad[64], inner[32];
    for (int i = 0; i < 64; i++) {
        uint8_t k = i < (int)kl ? (uint8_t)key[i] : 0;
        ipad[i] = k ^ 0x36;
        opad[i] = k ^ 0x5c;
    }
    return sha256_parts(ipad, 64, head, hl, body, body ? strlen(body) : 0, inner) &&
           sha256_parts(opad, 64, inner, 32, NULL, 0, out);
}

static void to_hex(const uint8_t mac[32], char hex[65])
{
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", mac[i]);
}

void mcpw_request_auth(char *out, size_t len, const char *key, long long ts, const char *method,
                       const char *path, const char *body)
{
    char head[192];
    int hl = snprintf(head, sizeof(head), "%lld\n%s\n%s\n", ts, method, path);
    uint8_t mac[32];
    if (hl <= 0 || hl >= (int)sizeof(head) || !mcpw_hmac(key, head, hl, body, mac))
        memset(mac, 0, sizeof(mac));  // the queue refuses it: like a wrong token
    char hex[65];
    to_hex(mac, hex);
    snprintf(out, len, "MCPW-HMAC %lld %s", ts, hex);
}

bool mcpw_answer_sig(const char *key, const char *auth, int code, const char *body, char hex[65])
{
    const char *req_sig = strrchr(auth, ' ');  // "MCPW-HMAC <ts> <hex>": the request's signature is the last part
    if (!req_sig) return false;
    char head[96];
    int hl = snprintf(head, sizeof(head), "%s\n%d\n", req_sig + 1, code);
    uint8_t mac[32];
    if (hl <= 0 || hl >= (int)sizeof(head) || !mcpw_hmac(key, head, hl, body, mac)) return false;
    to_hex(mac, hex);
    return true;
}

bool mcpw_answer_ok(const char *key, const char *auth, int code, const char *body, const char *sig_hex)
{
    char hex[65];
    if (!sig_hex || strlen(sig_hex) != 64 || !mcpw_answer_sig(key, auth, code, body, hex)) return false;
    uint8_t diff = 0;  // constant time
    for (int i = 0; i < 64; i++) diff |= (uint8_t)(hex[i] ^ tolower((unsigned char)sig_hex[i]));
    return diff == 0;
}

bool mcpw_request_ok(const char *key, const char *auth, const char *method, const char *path, const char *body,
                     long long *ts)
{
    if (!auth || strncmp(auth, "MCPW-HMAC ", 10)) return false;
    const char *p = auth + 10;
    if (!isdigit((unsigned char)*p)) return false;
    long long t = 0;
    for (; isdigit((unsigned char)*p) && t < 100000000000LL; p++) t = t * 10 + (*p - '0');
    if (*p != ' ' || strlen(p + 1) != 64) return false;
    char want[128];
    mcpw_request_auth(want, sizeof(want), key, t, method, path, body);
    size_t n = strlen(want);
    if (n != strlen(auth)) return false;
    uint8_t diff = 0;  // constant time
    for (size_t i = 0; i < n; i++) diff |= (uint8_t)(want[i] ^ auth[i]);
    if (diff) return false;
    if (ts) *ts = t;
    return true;
}

bool mcpw_nonce_ok(const char *nonce)
{
    if (!nonce || strlen(nonce) != 32) return false;
    for (int i = 0; i < 32; i++)
        if (!isxdigit((unsigned char)nonce[i])) return false;
    return true;
}

bool mcpw_hook_sig(const char *key, const char *nonce, const char *reason, const char *body, char hex[65])
{
    if (!mcpw_nonce_ok(nonce)) return false;
    char head[160];
    int hl = snprintf(head, sizeof(head), "hook\n%s\n%s\n", nonce, reason ? reason : "");
    uint8_t mac[32];
    if (hl <= 0 || hl >= (int)sizeof(head) || !mcpw_hmac(key, head, hl, body, mac)) return false;
    to_hex(mac, hex);
    return true;
}
