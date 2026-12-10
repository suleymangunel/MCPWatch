// Host side of the signature test: the watch's own signing code (main/mcpw_sign.c, built with
// -DMCPW_HOST_TEST) answers the vectors that test/sign_test.py sends on stdin, one per line:
//   R <key> <ts> <method> <path> <body hex>         -> prints the Authorization value
//   A <key> <auth hex> <code> <body hex> <sig>      -> prints "ok" or "bad"
// ("-" stands for an empty body). It first checks the built-in SHA-256 against FIPS 180-2 values.
//   cc -DMCPW_HOST_TEST -I../main sign_test.c ../main/mcpw_sign.c -o /tmp/st && python3 sign_test.py /tmp/st
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mcpw_sign.h"

bool mcpw_sha256_for_test(const void *data, size_t n, uint8_t out[32]);

static int unhex(const char *h, char *out, size_t cap)  // "-" = empty; returns the length
{
    if (!strcmp(h, "-")) { out[0] = 0; return 0; }
    size_t n = strlen(h) / 2;
    if (n >= cap) return -1;
    for (size_t i = 0; i < n; i++) {
        unsigned v;
        if (sscanf(h + 2 * i, "%2x", &v) != 1) return -1;
        out[i] = (char)v;
    }
    out[n] = 0;
    return (int)n;
}

static int sha_check(const char *msg, size_t n, const char *want)
{
    uint8_t d[32];
    char hex[65];
    mcpw_sha256_for_test(msg, n, d);
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", d[i]);
    if (strcmp(hex, want)) { fprintf(stderr, "SHA-256 known answer FAILED (%zu bytes)\n", n); return 1; }
    return 0;
}

int main(void)
{
    // FIPS 180-2 examples, and a message that crosses the 55/56-byte padding edge
    static char million[1000000];
    memset(million, 'a', sizeof(million));
    int bad = sha_check("", 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") |
              sha_check("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") |
              sha_check("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56,
                        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") |
              sha_check(million, sizeof(million), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    if (bad) return 2;

    static char line[40000], body[20000], auth[200];
    while (fgets(line, sizeof(line), stdin)) {
        line[strcspn(line, "\n")] = 0;
        char *f[7] = {0};
        int nf = 0;
        for (char *t = strtok(line, " "); t && nf < 7; t = strtok(NULL, " ")) f[nf++] = t;
        if (nf == 6 && !strcmp(f[0], "R")) {
            if (unhex(f[5], body, sizeof(body)) < 0) return 3;
            char out[128];
            mcpw_request_auth(out, sizeof(out), f[1], atoll(f[2]), f[3], f[4], body);
            puts(out);
        } else if (nf == 6 && !strcmp(f[0], "A")) {
            if (unhex(f[2], auth, sizeof(auth)) < 0 || unhex(f[4], body, sizeof(body)) < 0) return 3;
            puts(mcpw_answer_ok(f[1], auth, atoi(f[3]), body, f[5]) ? "ok" : "bad");
        } else if (nf == 6 && !strcmp(f[0], "V")) {  // V key auth-hex method path body-hex: the watch checks the Mac
            if (unhex(f[2], auth, sizeof(auth)) < 0 || unhex(f[5], body, sizeof(body)) < 0) return 3;
            long long ts = 0;
            bool ok = mcpw_request_ok(f[1], auth, f[3], f[4], body, &ts);
            if (ok) printf("ok %lld\n", ts); else puts("bad");
        } else if (nf == 5 && !strcmp(f[0], "S")) {  // S key auth-hex code body-hex: the watch signs its answer
            if (unhex(f[2], auth, sizeof(auth)) < 0 || unhex(f[4], body, sizeof(body)) < 0) return 3;
            char hex[65];
            puts(mcpw_answer_sig(f[1], auth, atoi(f[3]), body, hex) ? hex : "refused");
        } else if (nf == 5 && !strcmp(f[0], "H")) {  // H key nonce reason-hex body-hex
            static char why[64];
            if (unhex(f[3], why, sizeof(why)) < 0 || unhex(f[4], body, sizeof(body)) < 0) return 3;
            char hex[65];
            puts(mcpw_hook_sig(f[1], f[2], why, body, hex) ? hex : "refused");
        } else {
            fprintf(stderr, "bad vector line\n");
            return 3;
        }
        fflush(stdout);
    }
    return 0;
}
