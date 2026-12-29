/* TLS 1.3 / 1.2 client, certificate validation and the primitives they need */
#ifndef TLS_H
#define TLS_H
#include <stdint.h>
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;

/* hashes are named by digest size: 32, 48 or 64 (SHA-256/384/512) */
typedef struct { int size; u64 h[8]; u32 h32[8]; u8 buf[128]; u64 len; } Hash;
void hash_init(Hash *h, int size);
void hash_add(Hash *h, const void *d, int n);
void hash_get(const Hash *h, u8 *out);           /* does not disturb h */
void hmac(int alg, const u8 *key, int klen, const u8 *a, int alen, const u8 *b, int blen, u8 *out);

/* AEAD: kind 0 = AES-GCM (klen 16/32), 1 = ChaCha20-Poly1305. Returns 0 if the tag is wrong. */
void aead_seal(int kind, const u8 *key, int klen, const u8 *nonce, const u8 *aad, int alen, u8 *data, int n, u8 *tag);
int  aead_open(int kind, const u8 *key, int klen, const u8 *nonce, const u8 *aad, int alen, u8 *data, int n, const u8 *tag);

void aes_set_key(const u8 *key, int klen);       /* raw block cipher, used by WPA2 */
void aes_encrypt(const u8 *in, u8 *out);
void aes_decrypt(const u8 *in, u8 *out);
void x25519(u8 out[32], const u8 scalar[32], const u8 point[32]);
/* curve: 256 or 384. Points are uncompressed (04 X Y). */
int  ec_mul(int curve, const u8 *scalar, const u8 *point, u8 *out);   /* point 0 = generator */
int  ecdsa_verify(int curve, const u8 *point, const u8 *hash, int hlen, const u8 *sig, int slen);
int  rsa_verify(const u8 *n, int nlen, const u8 *e, int elen, int pss, int alg, const u8 *hash, const u8 *sig, int slen);

/* X.509 */
typedef struct { const u8 *p; int n; } Blob;
int  cert_verify_chain(const Blob *certs, int ncerts, const char *host, const char **why);
int  cert_check_signature(const Blob *cert, int scheme, const u8 *msg, int mlen, const u8 *sig, int slen);

void rng_stir(u32 v);
void rng_init(void);
void rng_bytes(u8 *out, int n);

/* client. The transport supplies tls_tx; decrypted data goes to tls_data. */
void tls_tx(const u8 *d, int n);
void tls_data(const u8 *d, int n);
void tls_start(const char *host);
int  tls_feed(const u8 *d, int n);               /* 0 = ok, -1 = failed (tls_error) */
void tls_write(const u8 *d, int n);
extern int tls_ready, tls_closed;
extern const char *tls_error;
#endif
