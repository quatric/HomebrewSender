#include "../src/sha256.h"
#include "../src/updater.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    char tag[40], name[160], hex[65];
    assert(upd_newer("v1.2.0", "1.1.1") && upd_newer("1.0", "0.99.9") && upd_newer("v1.1.10", "1.1.9"));
    assert(!upd_newer("1.1.1", "1.1.1") && !upd_newer("1.1.0", "1.1.1"));
    assert(!upd_newer("latest", "0.1") && !upd_newer("0.2", "0.0.0-dev") && !upd_newer("1.2-rc1", "1.1"));
    assert(upd_tag_from_url("https://github.com/quatric/X/releases/tag/v0.5.5", tag, sizeof tag) &&
           !strcmp(tag, "v0.5.5"));
    assert(!upd_tag_from_url("https://github.com/quatric/X/releases", tag, sizeof tag));
    assert(!upd_tag_from_url("https://github.com/quatric/X/releases/tag/v1;rm", tag, sizeof tag));
    assert(upd_asset_name("X", name, sizeof name) && strstr(name, "X-") == name);

    /* SHA-256 known answers */
    sha256_hex("", 0, hex);
    assert(!strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    sha256_hex("abc", 3, hex);
    assert(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, hex);
    assert(!strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    {
        /* a million 'a's, in odd-sized pieces */
        sha256_t c;
        unsigned char d[32], chunk[997];
        int i, left = 1000000;
        memset(chunk, 'a', sizeof chunk);
        sha256_init(&c);
        while (left > 0) {
            int k = left < (int)sizeof chunk ? left : (int)sizeof chunk;
            sha256_update(&c, chunk, (size_t)k);
            left -= k;
        }
        sha256_final(&c, d);
        for (i = 0; i < 32; i++)
            sprintf(hex + 2 * i, "%02x", d[i]);
        assert(!strcmp(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    }

    /* SHA256SUMS.txt: the right file with the right digest, nothing else */
    {
        const char *abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
        const char *sums = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855  other.zip\n"
                           "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  App-linux.tar.gz\n"
                           "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad *App-win.zip\r\n";
        assert(upd_sums_match(sums, "App-linux.tar.gz", abc));
        assert(upd_sums_match(sums, "App-win.zip", abc));
        assert(!upd_sums_match(sums, "other.zip", abc)); /* listed with a different digest */
        assert(!upd_sums_match(sums, "App-linux", abc)); /* a prefix of a name is not the name */
        assert(!upd_sums_match(sums, "missing.zip", abc));
        assert(!upd_sums_match("", "App-linux.tar.gz", abc));
    }
    puts("updater ok");
    return 0;
}
