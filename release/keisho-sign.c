/* Keisho release signing: makes the Ed25519 key pair, signs a channel's
 * manifest and checks a signature. Used by publish-channel.sh; the program
 * that verifies on the user's side is src/osd/updater.cpp.
 *
 *   keisho-sign keygen <private key file> <public key .inc file>
 *   keisho-sign sign   <private key file> <file> <signature file>
 *   keisho-sign verify <public key .inc file> <file> <signature file>
 *
 * The private key file holds 64 bytes as hex and must stay out of the
 * repository. The .inc file is the public key as a C initialiser, which is
 * what src/osd/update_key.inc is. A signature file is 64 bytes as hex.
 *
 * Build: cc -O2 -I3rdparty/tweetnacl release/keisho-sign.c \
 *            3rdparty/tweetnacl/tweetnacl.c -o keisho-sign
 */
#include "tweetnacl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void randombytes(unsigned char* out, unsigned long long size)
{
    FILE* random = fopen("/dev/urandom", "rb");
    if (random == NULL || fread(out, 1, (size_t)size, random) != (size_t)size) {
        fprintf(stderr, "keisho-sign: cannot read /dev/urandom\n");
        exit(2);
    }
    fclose(random);
}

static unsigned char* read_all(const char* path, size_t* size)
{
    FILE* file = fopen(path, "rb");
    if (file == NULL) {
        fprintf(stderr, "keisho-sign: cannot read %s\n", path);
        exit(2);
    }
    fseek(file, 0, SEEK_END);
    const long length = ftell(file);
    fseek(file, 0, SEEK_SET);
    unsigned char* data = malloc((size_t)length + 1);
    if (data == NULL || fread(data, 1, (size_t)length, file) != (size_t)length) {
        fprintf(stderr, "keisho-sign: cannot read %s\n", path);
        exit(2);
    }
    fclose(file);
    data[length] = 0;
    *size = (size_t)length;
    return data;
}

static void write_hex(const char* path, const unsigned char* data, size_t size)
{
    FILE* file = fopen(path, "w");
    if (file == NULL) {
        fprintf(stderr, "keisho-sign: cannot write %s\n", path);
        exit(2);
    }
    for (size_t i = 0; i < size; ++i) fprintf(file, "%02x", data[i]);
    fprintf(file, "\n");
    fclose(file);
}

/* Reads `count` bytes written as hex digits, in either form this program
 * writes: plain ("ab12...") or a C initialiser ("0xab, 0x12, ..."). */
static void read_hex(const char* path, unsigned char* out, size_t count)
{
    size_t         size = 0;
    unsigned char* text = read_all(path, &size);
    size_t         found = 0;
    int            high = -1;
    for (size_t i = 0; i < size; ++i) {
        const unsigned char c = text[i];
        if (c == '0' && i + 1 < size && (text[i + 1] == 'x' || text[i + 1] == 'X') && high < 0) {
            ++i;
            continue;
        }
        int value;
        if (c >= '0' && c <= '9') value = c - '0';
        else if (c >= 'a' && c <= 'f') value = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') value = c - 'A' + 10;
        else continue;
        if (high < 0) {
            high = value;
        } else {
            if (found < count) out[found] = (unsigned char)((high << 4) | value);
            ++found;
            high = -1;
        }
    }
    free(text);
    if (found != count) {
        fprintf(stderr, "keisho-sign: %s does not hold %zu bytes\n", path, count);
        exit(2);
    }
}

int main(int argc, char** argv)
{
    if (argc == 4 && strcmp(argv[1], "keygen") == 0) {
        unsigned char public_key[crypto_sign_PUBLICKEYBYTES];
        unsigned char secret_key[crypto_sign_SECRETKEYBYTES];
        FILE*         existing = fopen(argv[2], "rb");
        if (existing != NULL) {
            fclose(existing);
            fprintf(stderr, "keisho-sign: %s exists; a key is not overwritten\n", argv[2]);
            return 2;
        }
        crypto_sign_keypair(public_key, secret_key);
        write_hex(argv[2], secret_key, sizeof(secret_key));
        FILE* inc = fopen(argv[3], "w");
        if (inc == NULL) {
            fprintf(stderr, "keisho-sign: cannot write %s\n", argv[3]);
            return 2;
        }
        for (size_t i = 0; i < sizeof(public_key); ++i) {
            fprintf(inc, "0x%02x,%s", public_key[i], i % 8 == 7 ? "\n" : " ");
        }
        fclose(inc);
        return 0;
    }
    if (argc == 5 && strcmp(argv[1], "sign") == 0) {
        unsigned char secret_key[crypto_sign_SECRETKEYBYTES];
        read_hex(argv[2], secret_key, sizeof(secret_key));
        size_t             size = 0;
        unsigned char*     message = read_all(argv[3], &size);
        unsigned char*     signed_message = malloc(size + crypto_sign_BYTES);
        unsigned long long signed_size = 0;
        crypto_sign(signed_message, &signed_size, message, size, secret_key);
        write_hex(argv[4], signed_message, crypto_sign_BYTES);
        return 0;
    }
    if (argc == 5 && strcmp(argv[1], "verify") == 0) {
        unsigned char public_key[crypto_sign_PUBLICKEYBYTES];
        unsigned char signature[crypto_sign_BYTES];
        read_hex(argv[2], public_key, sizeof(public_key));
        read_hex(argv[4], signature, sizeof(signature));
        size_t             size = 0;
        unsigned char*     message = read_all(argv[3], &size);
        unsigned char*     signed_message = malloc(size + crypto_sign_BYTES);
        unsigned char*     opened = malloc(size + crypto_sign_BYTES);
        unsigned long long opened_size = 0;
        memcpy(signed_message, signature, crypto_sign_BYTES);
        memcpy(signed_message + crypto_sign_BYTES, message, size);
        if (crypto_sign_open(opened, &opened_size, signed_message, size + crypto_sign_BYTES, public_key) != 0) {
            fprintf(stderr, "keisho-sign: the signature does not match\n");
            return 1;
        }
        printf("ok\n");
        return 0;
    }
    fprintf(stderr, "usage: keisho-sign keygen <private key> <public key .inc>\n"
                    "       keisho-sign sign <private key> <file> <signature>\n"
                    "       keisho-sign verify <public key .inc> <file> <signature>\n");
    return 2;
}
