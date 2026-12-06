// apk.c: Android APK writing, signing and checking (tasks 3-30, 3-31). Contract in apk.h.

#include "apk.h"

// ================================================================ output buffer
static void apk_put(apk_buf* b, const void* data, i64 len) {
    if (len <= 0) return;
    if (b->overflow || b->len + len > b->cap) { b->overflow = 1; return; }
    bmf_memcpy(b->data + b->len, data, len);
    b->len += len;
}
static void apk_put_u8(apk_buf* b, u32 v) { u8 x = (u8)v; apk_put(b, &x, 1); }
static void apk_put_u16(apk_buf* b, u32 v) { u8 x[2] = { (u8)v, (u8)(v >> 8) }; apk_put(b, x, 2); }
static void apk_put_u32(apk_buf* b, u32 v) { u8 x[4] = { (u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24) }; apk_put(b, x, 4); }
static void apk_put_u64(apk_buf* b, u64 v) { apk_put_u32(b, (u32)v); apk_put_u32(b, (u32)(v >> 32)); }
static void apk_put_zeros(apk_buf* b, i64 n) { for (i64 i = 0; i < n; i++) apk_put_u8(b, 0); }
static void apk_set_u32(u8* p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static u32 apk_u16(const u8* p) { return (u32)p[0] | (u32)p[1] << 8; }
static u32 apk_u32(const u8* p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u64 apk_u64(const u8* p) { return (u64)apk_u32(p) | (u64)apk_u32(p + 4) << 32; }
static i64 apk_cstr_len(const char* s) { i64 n = 0; while (s[n]) n++; return n; }
static b32 apk_cstr_eq(const char* a, const char* b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

// ================================================================ SHA-256 (FIPS 180-4)
static const u32 APK_SHA256_K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static u32 apk_rotr(u32 x, u32 n) { return (x >> n) | (x << (32 - n)); }

static void apk_sha256_block(apk_sha256_state* h, const u8* block) {
    u32 w[64];
    for (i32 i = 0; i < 16; i++) w[i] = (u32)block[i * 4] << 24 | (u32)block[i * 4 + 1] << 16 | (u32)block[i * 4 + 2] << 8 | (u32)block[i * 4 + 3];
    for (i32 i = 16; i < 64; i++) {
        u32 s0 = apk_rotr(w[i - 15], 7) ^ apk_rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        u32 s1 = apk_rotr(w[i - 2], 17) ^ apk_rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u32 a = h->state[0], b = h->state[1], c = h->state[2], d = h->state[3];
    u32 e = h->state[4], f = h->state[5], g = h->state[6], k = h->state[7];
    for (i32 i = 0; i < 64; i++) {
        u32 t1 = k + (apk_rotr(e, 6) ^ apk_rotr(e, 11) ^ apk_rotr(e, 25)) + ((e & f) ^ (~e & g)) + APK_SHA256_K[i] + w[i];
        u32 t2 = (apk_rotr(a, 2) ^ apk_rotr(a, 13) ^ apk_rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h->state[0] += a; h->state[1] += b; h->state[2] += c; h->state[3] += d;
    h->state[4] += e; h->state[5] += f; h->state[6] += g; h->state[7] += k;
}

void apk_sha256_init(apk_sha256_state* h) {
    static const u32 initial[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    for (i32 i = 0; i < 8; i++) h->state[i] = initial[i];
    h->length = 0;
    h->used = 0;
}

void apk_sha256_update(apk_sha256_state* h, const void* data, i64 len) {
    const u8* p = (const u8*)data;
    h->length += (u64)len;
    while (len > 0) {
        if (h->used == 0 && len >= 64) { apk_sha256_block(h, p); p += 64; len -= 64; continue; }
        i64 take = 64 - h->used < len ? 64 - h->used : len;
        bmf_memcpy(h->block + h->used, p, take);
        h->used += (i32)take; p += take; len -= take;
        if (h->used == 64) { apk_sha256_block(h, h->block); h->used = 0; }
    }
}

void apk_sha256_final(apk_sha256_state* h, u8 out[32]) {
    u64 bits = h->length * 8;
    u8 pad = 0x80;
    u64 length = h->length;
    apk_sha256_update(h, &pad, 1);
    u8 zero = 0;
    while (h->used != 56) apk_sha256_update(h, &zero, 1);
    u8 tail[8];
    for (i32 i = 0; i < 8; i++) tail[i] = (u8)(bits >> (56 - 8 * i));
    apk_sha256_update(h, tail, 8);
    h->length = length;
    for (i32 i = 0; i < 8; i++) {
        out[i * 4] = (u8)(h->state[i] >> 24); out[i * 4 + 1] = (u8)(h->state[i] >> 16);
        out[i * 4 + 2] = (u8)(h->state[i] >> 8); out[i * 4 + 3] = (u8)h->state[i];
    }
}

void apk_sha256(const void* data, i64 len, u8 out[32]) {
    apk_sha256_state h;
    apk_sha256_init(&h);
    apk_sha256_update(&h, data, len);
    apk_sha256_final(&h, out);
}

// ================================================================ big integers
// Invariant: limbs at and above n are zero.
static void apk_bn_norm(apk_bn* a) { while (a->n > 0 && a->v[a->n - 1] == 0) a->n--; }
static void apk_bn_zero(apk_bn* a) { bmf_memset(a, 0, (i64)sizeof *a); }
static b32 apk_bn_is_zero(const apk_bn* a) { return a->n == 0; }
static b32 apk_bn_is_u32(const apk_bn* a, u32 v) { return v == 0 ? a->n == 0 : (a->n == 1 && a->v[0] == v); }

void apk_bn_from_u32(apk_bn* r, u32 value) { apk_bn_zero(r); r->v[0] = value; r->n = value ? 1 : 0; }

b32 apk_bn_from_bytes(apk_bn* r, const u8* bytes, i64 len) {
    apk_bn_zero(r);
    while (len > 0 && bytes[0] == 0) { bytes++; len--; }
    if (len > (i64)APK_BN_MAX * 4) return 0;
    for (i64 i = 0; i < len; i++) {
        i64 from_end = len - 1 - i;
        r->v[from_end / 4] |= (u32)bytes[i] << (8 * (from_end % 4));
    }
    r->n = (i32)((len + 3) / 4);
    apk_bn_norm(r);
    return 1;
}

b32 apk_bn_to_bytes(const apk_bn* a, u8* out, i64 len) {
    for (i64 i = 0; i < len; i++) {
        i64 from_end = len - 1 - i;
        out[i] = from_end / 4 < APK_BN_MAX ? (u8)(a->v[from_end / 4] >> (8 * (from_end % 4))) : 0;
    }
    return (apk_bn_bits(a) + 7) / 8 <= len;
}

i32 apk_bn_bits(const apk_bn* a) {
    if (a->n == 0) return 0;
    return 32 * (a->n - 1) + (32 - __builtin_clz(a->v[a->n - 1]));
}

static u32 apk_bn_bit(const apk_bn* a, i32 i) { return (a->v[i / 32] >> (i % 32)) & 1u; }

i32 apk_bn_cmp(const apk_bn* a, const apk_bn* b) {
    if (a->n != b->n) return a->n < b->n ? -1 : 1;
    for (i32 i = a->n - 1; i >= 0; i--) if (a->v[i] != b->v[i]) return a->v[i] < b->v[i] ? -1 : 1;
    return 0;
}

static void apk_bn_add(apk_bn* r, const apk_bn* a, const apk_bn* b) {
    apk_bn t;
    apk_bn_zero(&t);
    i32 n = a->n > b->n ? a->n : b->n;
    u64 carry = 0;
    for (i32 i = 0; i < n; i++) {
        u64 s = (u64)a->v[i] + b->v[i] + carry;
        t.v[i] = (u32)s;
        carry = s >> 32;
    }
    if (carry && n < APK_BN_MAX) t.v[n++] = (u32)carry;
    t.n = n;
    apk_bn_norm(&t);
    *r = t;
}

static void apk_bn_sub(apk_bn* r, const apk_bn* a, const apk_bn* b) {   // a >= b
    apk_bn t;
    apk_bn_zero(&t);
    u64 borrow = 0;
    for (i32 i = 0; i < a->n; i++) {
        u64 d = (u64)a->v[i] - b->v[i] - borrow;
        t.v[i] = (u32)d;
        borrow = (d >> 63) & 1u;
    }
    t.n = a->n;
    apk_bn_norm(&t);
    *r = t;
}

static void apk_bn_add_u32(apk_bn* r, const apk_bn* a, u32 v) { apk_bn b; apk_bn_from_u32(&b, v); apk_bn_add(r, a, &b); }
static void apk_bn_sub_u32(apk_bn* r, const apk_bn* a, u32 v) { apk_bn b; apk_bn_from_u32(&b, v); apk_bn_sub(r, a, &b); }

static void apk_bn_mul(apk_bn* r, const apk_bn* a, const apk_bn* b) {   // a->n + b->n <= APK_BN_MAX
    apk_bn t;
    apk_bn_zero(&t);
    if (a->n + b->n > APK_BN_MAX) bmf_panic("apk: big integer product too large");
    for (i32 i = 0; i < a->n; i++) {
        u64 carry = 0;
        for (i32 j = 0; j < b->n; j++) {
            u64 cur = (u64)a->v[i] * b->v[j] + t.v[i + j] + carry;
            t.v[i + j] = (u32)cur;
            carry = cur >> 32;
        }
        t.v[i + b->n] = (u32)carry;
    }
    t.n = a->n + b->n;
    apk_bn_norm(&t);
    *r = t;
}

static void apk_bn_mul_u32(apk_bn* r, const apk_bn* a, u32 m) { apk_bn b; apk_bn_from_u32(&b, m); apk_bn_mul(r, a, &b); }

static u32 apk_bn_divmod_u32(apk_bn* q, const apk_bn* a, u32 d) {   // returns a % d; q (may be 0) = a / d
    apk_bn t;
    apk_bn_zero(&t);
    u64 rem = 0;
    for (i32 i = a->n - 1; i >= 0; i--) {
        u64 cur = rem << 32 | a->v[i];
        t.v[i] = (u32)(cur / d);
        rem = cur % d;
    }
    t.n = a->n;
    apk_bn_norm(&t);
    if (q) *q = t;
    return (u32)rem;
}

static void apk_bn_shr(apk_bn* a, i32 bits) {   // in place
    i32 limbs = bits / 32, shift = bits % 32;
    for (i32 i = 0; i < APK_BN_MAX; i++) {
        u64 lo = i + limbs < APK_BN_MAX ? a->v[i + limbs] : 0;
        u64 hi = i + limbs + 1 < APK_BN_MAX ? a->v[i + limbs + 1] : 0;
        a->v[i] = (u32)((lo | hi << 32) >> shift);
    }
    a->n = APK_BN_MAX;
    apk_bn_norm(a);
}

static void apk_bn_shl(apk_bn* a, i32 bits) {   // in place; the result must fit
    i32 limbs = bits / 32, shift = bits % 32;
    if (apk_bn_bits(a) + bits > 32 * APK_BN_MAX) bmf_panic("apk: big integer shift too large");
    for (i32 i = APK_BN_MAX - 1; i >= 0; i--) {
        u64 hi = i - limbs >= 0 ? a->v[i - limbs] : 0;
        u64 lo = i - limbs - 1 >= 0 ? a->v[i - limbs - 1] : 0;
        a->v[i] = (u32)(((hi << 32 | lo) << shift) >> 32);
    }
    a->n = APK_BN_MAX;
    apk_bn_norm(a);
}

void apk_bn_divmod(apk_bn* q, apk_bn* r, const apk_bn* a, const apk_bn* m) {
    apk_bn quotient, rem;
    apk_bn_zero(&quotient);
    apk_bn_zero(&rem);
    if (apk_bn_is_zero(m)) bmf_panic("apk: division by zero");
    for (i32 bit = apk_bn_bits(a) - 1; bit >= 0; bit--) {
        // rem = rem * 2 + bit (rem < m, so it stays below 2m and within m->n + 1 limbs)
        u32 carry = apk_bn_bit(a, bit);
        for (i32 i = 0; i < rem.n + 1 && i < APK_BN_MAX; i++) {
            u32 next = rem.v[i] >> 31;
            rem.v[i] = rem.v[i] << 1 | carry;
            carry = next;
        }
        if (rem.n < APK_BN_MAX) rem.n++;
        apk_bn_norm(&rem);
        if (apk_bn_cmp(&rem, m) >= 0) {
            apk_bn_sub(&rem, &rem, m);
            quotient.v[bit / 32] |= 1u << (bit % 32);
        }
    }
    quotient.n = APK_BN_MAX;
    apk_bn_norm(&quotient);
    if (q) *q = quotient;
    if (r) *r = rem;
}

static void apk_bn_mod(apk_bn* r, const apk_bn* a, const apk_bn* m) { apk_bn_divmod(0, r, a, m); }

static void apk_bn_gcd(apk_bn* r, const apk_bn* a_in, const apk_bn* b_in) {   // binary GCD
    apk_bn a = *a_in, b = *b_in;
    if (apk_bn_is_zero(&a)) { *r = b; return; }
    if (apk_bn_is_zero(&b)) { *r = a; return; }
    i32 shift = 0;
    while (((a.v[0] | b.v[0]) & 1u) == 0) { apk_bn_shr(&a, 1); apk_bn_shr(&b, 1); shift++; }
    while ((a.v[0] & 1u) == 0) apk_bn_shr(&a, 1);
    while (!apk_bn_is_zero(&b)) {
        while ((b.v[0] & 1u) == 0) apk_bn_shr(&b, 1);
        if (apk_bn_cmp(&a, &b) > 0) { apk_bn t = a; a = b; b = t; }
        apk_bn_sub(&b, &b, &a);
    }
    apk_bn_shl(&a, shift);
    *r = a;
}

// ---------------------------------------------------------------- Montgomery arithmetic (odd m)
typedef struct apk_mont {
    apk_bn m;
    i32 n;          // limbs of m
    u32 m0inv;      // -m^-1 mod 2^32
    apk_bn r2;      // R^2 mod m, R = 2^(32 n)
    apk_bn one;     // R mod m (1 in the Montgomery domain)
} apk_mont;

static void apk_mont_mul(apk_bn* r, const apk_bn* a, const apk_bn* b, const apk_mont* c) {   // a, b < m
    u32 t[APK_BN_MAX + 2];
    i32 n = c->n;
    bmf_memset(t, 0, (i64)sizeof t);
    for (i32 i = 0; i < n; i++) {
        u64 carry = 0;
        for (i32 j = 0; j < n; j++) {
            u64 cur = (u64)a->v[j] * b->v[i] + t[j] + carry;
            t[j] = (u32)cur;
            carry = cur >> 32;
        }
        u64 cur = (u64)t[n] + carry;
        t[n] = (u32)cur;
        t[n + 1] = (u32)(cur >> 32);
        u32 factor = t[0] * c->m0inv;
        cur = (u64)factor * c->m.v[0] + t[0];
        carry = cur >> 32;
        for (i32 j = 1; j < n; j++) {
            cur = (u64)factor * c->m.v[j] + t[j] + carry;
            t[j - 1] = (u32)cur;
            carry = cur >> 32;
        }
        cur = (u64)t[n] + carry;
        t[n - 1] = (u32)cur;
        t[n] = t[n + 1] + (u32)(cur >> 32);
    }
    apk_bn result;
    apk_bn_zero(&result);
    for (i32 i = 0; i <= n; i++) result.v[i] = t[i];
    result.n = n + 1;
    apk_bn_norm(&result);
    if (apk_bn_cmp(&result, &c->m) >= 0) apk_bn_sub(&result, &result, &c->m);
    *r = result;
}

static void apk_mont_init(apk_mont* c, const apk_bn* m) {
    c->m = *m;
    c->n = m->n;
    u32 x = 1;
    for (i32 i = 0; i < 5; i++) x = x * (2u - m->v[0] * x);   // Newton: m x = 1 mod 2^32
    c->m0inv = 0u - x;
    // R^2 mod m: R mod m by division, then 32 n doublings mod m (2^(64 n) itself would not fit).
    apk_bn r;
    apk_bn_zero(&r);
    r.v[c->n] = 1;
    r.n = c->n + 1;
    apk_bn_mod(&r, &r, m);
    for (i32 i = 0; i < 32 * c->n; i++) {
        apk_bn_add(&r, &r, &r);
        if (apk_bn_cmp(&r, m) >= 0) apk_bn_sub(&r, &r, m);
    }
    c->r2 = r;
    apk_bn one;
    apk_bn_from_u32(&one, 1);
    apk_mont_mul(&c->one, &one, &c->r2, c);
}

static void apk_mont_pow(apk_bn* r, const apk_bn* x, const apk_bn* exponent, const apk_mont* c) {   // x, r in the Montgomery domain
    apk_bn acc = c->one;
    for (i32 bit = apk_bn_bits(exponent) - 1; bit >= 0; bit--) {
        apk_mont_mul(&acc, &acc, &acc, c);
        if (apk_bn_bit(exponent, bit)) apk_mont_mul(&acc, &acc, x, c);
    }
    *r = acc;
}

void apk_bn_modexp(apk_bn* r, const apk_bn* base, const apk_bn* exponent, const apk_bn* m) {
    apk_mont c;
    apk_mont_init(&c, m);
    apk_bn b;
    apk_bn_mod(&b, base, m);
    apk_bn x, acc, one;
    apk_mont_mul(&x, &b, &c.r2, &c);
    apk_mont_pow(&acc, &x, exponent, &c);
    apk_bn_from_u32(&one, 1);
    apk_mont_mul(r, &acc, &one, &c);
}

// ================================================================ random bytes
void apk_random_init(apk_random* r, const u8 seed[32]) {
    bmf_memcpy(r->seed, seed, 32);
    r->counter = 0;
    r->used = 32;
}

void apk_random_bytes(apk_random* r, u8* out, i64 len) {
    for (i64 i = 0; i < len; i++) {
        if (r->used == 32) {
            u8 counter_block[40];
            bmf_memcpy(counter_block, r->seed, 32);
            for (i32 k = 0; k < 8; k++) counter_block[32 + k] = (u8)(r->counter >> (8 * k));
            r->counter++;
            apk_sha256(counter_block, 40, r->block);
            r->used = 0;
        }
        out[i] = r->block[r->used++];
    }
}

// A random value in [low, high] for high > low (the extra 64 bits make the bias negligible).
static void apk_bn_random_range(apk_bn* r, const apk_bn* low, const apk_bn* high, apk_random* random) {
    apk_bn span, raw;
    apk_bn_sub(&span, high, low);
    apk_bn_add_u32(&span, &span, 1);
    u8 bytes[APK_BN_MAX * 4];
    i64 len = (apk_bn_bits(&span) + 64 + 7) / 8;
    if (len > (i64)sizeof bytes) len = (i64)sizeof bytes;
    apk_random_bytes(random, bytes, len);
    apk_bn_from_bytes(&raw, bytes, len);
    apk_bn_mod(&raw, &raw, &span);
    apk_bn_add(r, &raw, low);
}

// ================================================================ primes and RSA
static u16 apk_small_primes[400];
static i32 apk_small_prime_count;

static void apk_small_primes_init(void) {   // the primes below 2000 (sieve)
    if (apk_small_prime_count) return;
    u8 composite[2000];
    bmf_memset(composite, 0, (i64)sizeof composite);
    for (i32 i = 2; i < 2000; i++) {
        if (composite[i]) continue;
        apk_small_primes[apk_small_prime_count++] = (u16)i;
        for (i32 j = i * i; j < 2000; j += i) composite[j] = 1;
    }
}

b32 apk_bn_probably_prime(const apk_bn* w, i32 rounds, apk_random* random) {
    apk_small_primes_init();
    if (apk_bn_bits(w) < 2) return 0;   // 0 and 1
    for (i32 i = 0; i < apk_small_prime_count; i++) if (apk_bn_divmod_u32(0, w, apk_small_primes[i]) == 0) return apk_bn_is_u32(w, apk_small_primes[i]);
    if (apk_bn_bits(w) <= 21) return 1;   // below 2000^2 with no prime factor below 2000
    apk_bn w1, m;
    apk_bn_sub_u32(&w1, w, 1);
    m = w1;
    i32 a = 0;
    while ((m.v[0] & 1u) == 0) { apk_bn_shr(&m, 1); a++; }
    apk_mont c;
    apk_mont_init(&c, w);
    apk_bn minus_one;
    apk_mont_mul(&minus_one, &w1, &c.r2, &c);
    apk_bn two, high;
    apk_bn_from_u32(&two, 2);
    apk_bn_sub_u32(&high, w, 2);
    for (i32 round = 0; round < rounds; round++) {
        apk_bn b, x, z;
        apk_bn_random_range(&b, &two, &high, random);
        apk_mont_mul(&x, &b, &c.r2, &c);
        apk_mont_pow(&z, &x, &m, &c);
        if (apk_bn_cmp(&z, &c.one) == 0 || apk_bn_cmp(&z, &minus_one) == 0) continue;
        b32 passed = 0;
        for (i32 j = 1; j < a && !passed; j++) {
            apk_mont_mul(&z, &z, &z, &c);
            if (apk_bn_cmp(&z, &minus_one) == 0) passed = 1;
            else if (apk_bn_cmp(&z, &c.one) == 0) return 0;
        }
        if (!passed) return 0;
    }
    return 1;
}

enum { APK_RSA_E = 65537, APK_RSA_ROUNDS = 8 };

static void apk_rsa_prime(apk_bn* p, i32 bits, apk_random* random) {   // bits a multiple of 8
    u8 bytes[APK_BN_MAX * 4];
    i64 len = bits / 8;
    for (;;) {
        apk_random_bytes(random, bytes, len);
        bytes[0] |= 0xC0;          // the top two bits: p q has exactly 2 * bits bits
        bytes[len - 1] |= 1;       // odd
        apk_bn_from_bytes(p, bytes, len);
        if (apk_bn_divmod_u32(0, p, APK_RSA_E) == 1) continue;   // e must not divide p - 1
        if (apk_bn_probably_prime(p, APK_RSA_ROUNDS, random)) return;
    }
}

// Inverse of a mod m for small coprime values (extended Euclid).
static i64 apk_inverse_small(i64 a, i64 m) {
    i64 t = 0, new_t = 1, r = m, new_r = a % m;
    while (new_r) {
        i64 q = r / new_r;
        i64 x = t - q * new_t; t = new_t; new_t = x;
        x = r - q * new_r; r = new_r; new_r = x;
    }
    if (r != 1) return -1;
    return t < 0 ? t + m : t;
}

// The private exponent and CRT values from p, q, e (e prime and small). 0 when e is not coprime.
static b32 apk_rsa_complete(apk_rsa_key* key) {
    apk_bn p1, q1, g, product, lambda, k_lambda;
    apk_bn_sub_u32(&p1, &key->p, 1);
    apk_bn_sub_u32(&q1, &key->q, 1);
    apk_bn_gcd(&g, &p1, &q1);
    apk_bn_mul(&product, &p1, &q1);
    apk_bn_divmod(&lambda, 0, &product, &g);
    u32 e = key->e.v[0];
    i64 rem = apk_bn_divmod_u32(0, &lambda, e);
    i64 inverse = apk_inverse_small(rem, e);
    if (rem == 0 || inverse < 0) return 0;
    u32 k = (u32)((e - inverse) % e);   // k lambda = -1 mod e, so (k lambda + 1) / e is exact
    apk_bn_mul_u32(&k_lambda, &lambda, k);
    apk_bn_add_u32(&k_lambda, &k_lambda, 1);
    if (apk_bn_divmod_u32(&key->d, &k_lambda, e) != 0) return 0;
    apk_bn_mod(&key->dp, &key->d, &p1);
    apk_bn_mod(&key->dq, &key->d, &q1);
    apk_bn p2;
    apk_bn_sub_u32(&p2, &key->p, 2);
    apk_bn_modexp(&key->qinv, &key->q, &p2, &key->p);   // q^(p-2) = q^-1 mod p (p prime)
    return 1;
}

b32 apk_rsa_generate(apk_rsa_key* key, i32 bits, apk_random* random) {
    if (bits < 1024 || bits > 4096 || bits % 64) return 0;
    bmf_memset(key, 0, (i64)sizeof *key);
    apk_bn_from_u32(&key->e, APK_RSA_E);
    for (;;) {
        apk_rsa_prime(&key->p, bits / 2, random);
        apk_rsa_prime(&key->q, bits / 2, random);
        i32 order = apk_bn_cmp(&key->p, &key->q);
        if (order == 0) continue;
        if (order < 0) { apk_bn t = key->p; key->p = key->q; key->q = t; }   // p > q, as OpenSSL
        apk_bn difference;   // |p - q| > 2^(bits/2 - 100) (FIPS 186-4 B.3.3)
        apk_bn_sub(&difference, &key->p, &key->q);
        if (apk_bn_bits(&difference) <= bits / 2 - 100) continue;
        apk_bn_mul(&key->n, &key->p, &key->q);
        if (apk_bn_bits(&key->n) != bits || !apk_rsa_complete(key)) continue;
        if (apk_bn_bits(&key->d) <= bits / 2) continue;   // d > 2^(bits/2) (FIPS 186-4 B.3.1)
        key->bits = bits;
        return 1;
    }
}

b32 apk_rsa_check(const apk_rsa_key* key, apk_random* random, const char** why) {
    apk_bn t, p1, q1, g, product, lambda;
    apk_bn_mul(&t, &key->p, &key->q);
    if (apk_bn_cmp(&t, &key->n) != 0) { *why = "n is not p q"; return 0; }
    if (apk_bn_bits(&key->n) != key->bits || key->bits < 1024) { *why = "the key has fewer than 1024 bits"; return 0; }
    if (!apk_bn_probably_prime(&key->p, APK_RSA_ROUNDS, random)) { *why = "p is not prime"; return 0; }
    if (!apk_bn_probably_prime(&key->q, APK_RSA_ROUNDS, random)) { *why = "q is not prime"; return 0; }
    apk_bn_sub_u32(&p1, &key->p, 1);
    apk_bn_sub_u32(&q1, &key->q, 1);
    apk_bn_gcd(&g, &p1, &q1);
    apk_bn_mul(&product, &p1, &q1);
    apk_bn_divmod(&lambda, 0, &product, &g);
    apk_bn_mul(&t, &key->e, &key->d);
    apk_bn_mod(&t, &t, &lambda);
    if (!apk_bn_is_u32(&t, 1)) { *why = "e d is not 1 mod lcm(p-1, q-1)"; return 0; }
    apk_bn_mod(&t, &key->d, &p1);
    if (apk_bn_cmp(&t, &key->dp) != 0) { *why = "dp is not d mod (p-1)"; return 0; }
    apk_bn_mod(&t, &key->d, &q1);
    if (apk_bn_cmp(&t, &key->dq) != 0) { *why = "dq is not d mod (q-1)"; return 0; }
    apk_bn_mul(&t, &key->qinv, &key->q);
    apk_bn_mod(&t, &t, &key->p);
    if (!apk_bn_is_u32(&t, 1)) { *why = "qinv q is not 1 mod p"; return 0; }
    return 1;
}

// EMSA-PKCS1-v1_5 (RFC 8017 9.2) for SHA-256: 00 01 FF..FF 00 DigestInfo(sha256, digest).
static const u8 APK_SHA256_DIGEST_INFO[19] = { 0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20 };

static void apk_emsa_pkcs1_sha256(const u8 digest[32], u8* em, i64 k) {   // k >= 62
    em[0] = 0x00;
    em[1] = 0x01;
    for (i64 i = 2; i < k - 52; i++) em[i] = 0xFF;
    em[k - 52] = 0x00;
    bmf_memcpy(em + k - 51, APK_SHA256_DIGEST_INFO, 19);
    bmf_memcpy(em + k - 32, digest, 32);
}

b32 apk_rsa_verify_sha256(const apk_bn* n, const apk_bn* e, const u8 digest[32], const u8* signature, i64 signature_len) {
    i64 k = (apk_bn_bits(n) + 7) / 8;
    if (k < 62 || k > 512 || signature_len != k || (n->v[0] & 1u) == 0) return 0;
    apk_bn s, m;
    apk_bn_from_bytes(&s, signature, signature_len);
    if (apk_bn_cmp(&s, n) >= 0) return 0;
    apk_bn_modexp(&m, &s, e, n);
    u8 expected[512], actual[512];
    apk_emsa_pkcs1_sha256(digest, expected, k);
    if (!apk_bn_to_bytes(&m, actual, k)) return 0;
    return bmf_memcmp(expected, actual, k) == 0;
}

b32 apk_rsa_sign_sha256(const apk_rsa_key* key, const u8 digest[32], u8* out) {
    i64 k = (key->bits + 7) / 8;
    if (k < 62 || k > 512) return 0;
    u8 em[512];
    apk_emsa_pkcs1_sha256(digest, em, k);
    apk_bn m, s;
    apk_bn_from_bytes(&m, em, k);
    apk_bn_modexp(&s, &m, &key->d, &key->n);
    if (!apk_bn_to_bytes(&s, out, k)) return 0;
    return apk_rsa_verify_sha256(&key->n, &key->e, digest, out, k);
}

// ================================================================ DER (X.690)
static void apk_der_header(apk_buf* out, u8 tag, i64 len) {
    apk_put_u8(out, tag);
    if (len < 0x80) apk_put_u8(out, (u32)len);
    else if (len < 0x100) { apk_put_u8(out, 0x81); apk_put_u8(out, (u32)len); }
    else if (len < 0x10000) { apk_put_u8(out, 0x82); apk_put_u8(out, (u32)(len >> 8)); apk_put_u8(out, (u32)len); }
    else { apk_put_u8(out, 0x83); apk_put_u8(out, (u32)(len >> 16)); apk_put_u8(out, (u32)(len >> 8)); apk_put_u8(out, (u32)len); }
}

static void apk_der_put(apk_buf* out, u8 tag, const u8* content, i64 len) { apk_der_header(out, tag, len); apk_put(out, content, len); }

static void apk_der_integer(apk_buf* out, const apk_bn* a) {
    u8 bytes[APK_BN_MAX * 4 + 1];
    i64 len = (apk_bn_bits(a) + 7) / 8;
    if (len == 0) len = 1;
    bytes[0] = 0;
    apk_bn_to_bytes(a, bytes + 1, len);
    b32 pad = (bytes[1] & 0x80) != 0;   // a positive INTEGER whose first byte has the top bit needs a leading zero
    apk_der_put(out, 0x02, pad ? bytes : bytes + 1, len + (pad ? 1 : 0));
}

static const u8 APK_OID_RSA_ENCRYPTION[] = { 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01 };
static const u8 APK_OID_SHA256_WITH_RSA[] = { 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b };
static const u8 APK_OID_COMMON_NAME[] = { 0x06, 0x03, 0x55, 0x04, 0x03 };

static void apk_der_algorithm(apk_buf* out, const u8* oid, i64 oid_len) {   // SEQUENCE { oid, NULL }
    apk_der_header(out, 0x30, oid_len + 2);
    apk_put(out, oid, oid_len);
    apk_put_u8(out, 0x05);
    apk_put_u8(out, 0x00);
}

b32 apk_der_read(const u8* data, i64 len, i64* at, apk_der* out) {
    i64 p = *at;
    if (p + 2 > len) return 0;
    out->tag = data[p++];
    i64 length = data[p++];
    if (length & 0x80) {
        i32 count = (i32)(length & 0x7F);
        if (count < 1 || count > 4 || p + count > len) return 0;
        length = 0;
        for (i32 i = 0; i < count; i++) length = length << 8 | data[p++];
    }
    if (length > len - p) return 0;
    out->content = data + p;
    out->len = length;
    *at = p + length;
    return 1;
}

static b32 apk_der_read_integer(const u8* data, i64 len, i64* at, apk_bn* out) {
    apk_der e;
    if (!apk_der_read(data, len, at, &e) || e.tag != 0x02 || e.len == 0 || (e.content[0] & 0x80)) return 0;
    return apk_bn_from_bytes(out, e.content, e.len);
}

void apk_der_public_key(const apk_rsa_key* key, apk_buf* out) {
    u8 rsa_memory[APK_BN_MAX * 4 + 64], bits_memory[APK_BN_MAX * 4 + 96], alg_memory[32];
    apk_buf ints = apk_buf_make(rsa_memory, (i64)sizeof rsa_memory);
    apk_der_integer(&ints, &key->n);
    apk_der_integer(&ints, &key->e);
    apk_buf bit_string = apk_buf_make(bits_memory, (i64)sizeof bits_memory);
    apk_put_u8(&bit_string, 0x00);   // no unused bits
    apk_der_put(&bit_string, 0x30, ints.data, ints.len);
    apk_buf alg = apk_buf_make(alg_memory, (i64)sizeof alg_memory);
    apk_der_algorithm(&alg, APK_OID_RSA_ENCRYPTION, (i64)sizeof APK_OID_RSA_ENCRYPTION);
    i64 bit_string_header = bit_string.len < 0x80 ? 2 : bit_string.len < 0x100 ? 3 : 4;
    apk_der_header(out, 0x30, alg.len + bit_string_header + bit_string.len);
    apk_put(out, alg.data, alg.len);
    apk_der_put(out, 0x03, bit_string.data, bit_string.len);
    if (ints.overflow || bit_string.overflow) out->overflow = 1;
}

b32 apk_der_read_public_key(const u8* data, i64 len, apk_bn* n, apk_bn* e) {
    i64 at = 0, inner = 0;
    apk_der spki, alg, bits, oid, seq;
    if (!apk_der_read(data, len, &at, &spki) || spki.tag != 0x30 || at != len) return 0;
    if (!apk_der_read(spki.content, spki.len, &inner, &alg) || alg.tag != 0x30) return 0;
    i64 alg_at = 0;
    if (!apk_der_read(alg.content, alg.len, &alg_at, &oid) || oid.tag != 0x06) return 0;
    if (oid.len != (i64)sizeof APK_OID_RSA_ENCRYPTION - 2 || bmf_memcmp(oid.content, APK_OID_RSA_ENCRYPTION + 2, oid.len) != 0) return 0;
    if (!apk_der_read(spki.content, spki.len, &inner, &bits) || bits.tag != 0x03 || bits.len < 1 || bits.content[0] != 0) return 0;
    i64 key_at = 0;
    if (!apk_der_read(bits.content + 1, bits.len - 1, &key_at, &seq) || seq.tag != 0x30) return 0;
    i64 int_at = 0;
    if (!apk_der_read_integer(seq.content, seq.len, &int_at, n)) return 0;
    if (!apk_der_read_integer(seq.content, seq.len, &int_at, e)) return 0;
    return int_at == seq.len;
}

b32 apk_der_certificate_public_key(const u8* cert, i64 len, const u8** spki, i64* spki_len) {
    i64 at = 0, tbs_at = 0;
    apk_der certificate, tbs, element;
    if (!apk_der_read(cert, len, &at, &certificate) || certificate.tag != 0x30) return 0;
    if (!apk_der_read(certificate.content, certificate.len, &tbs_at, &tbs) || tbs.tag != 0x30) return 0;
    i64 p = 0;
    if (tbs.len > 0 && tbs.content[0] == 0xA0 && !apk_der_read(tbs.content, tbs.len, &p, &element)) return 0;   // [0] version
    for (i32 i = 0; i < 5; i++) if (!apk_der_read(tbs.content, tbs.len, &p, &element)) return 0;   // serial, signature, issuer, validity, subject
    i64 start = p;
    if (!apk_der_read(tbs.content, tbs.len, &p, &element) || element.tag != 0x30) return 0;
    *spki = tbs.content + start;
    *spki_len = p - start;
    return 1;
}

static void apk_der_name(apk_buf* out, const char* common_name) {   // Name: SEQUENCE { SET { SEQUENCE { CN, UTF8String } } }
    i64 cn_len = apk_cstr_len(common_name);
    i64 attr_len = (i64)sizeof APK_OID_COMMON_NAME + 2 + cn_len;
    apk_der_header(out, 0x30, attr_len + 4);
    apk_der_header(out, 0x31, attr_len + 2);
    apk_der_header(out, 0x30, attr_len);
    apk_put(out, APK_OID_COMMON_NAME, (i64)sizeof APK_OID_COMMON_NAME);
    apk_der_put(out, 0x0C, (const u8*)common_name, cn_len);
}

b32 apk_x509_self_signed(const apk_rsa_key* key, const char* common_name, apk_buf* out) {
    if (apk_cstr_len(common_name) > 64) return 0;
    u8 tbs_memory[4096], spki_memory[1200], cert_memory[4800], signature[512];
    apk_buf spki = apk_buf_make(spki_memory, (i64)sizeof spki_memory);
    apk_der_public_key(key, &spki);
    // The serial: SHA-256(n) bytes 0..7, top bit cleared (a positive INTEGER), never zero.
    u8 n_bytes[APK_BN_MAX * 4], hash[32];
    i64 n_len = (key->bits + 7) / 8;
    apk_bn_to_bytes(&key->n, n_bytes, n_len);
    apk_sha256(n_bytes, n_len, hash);
    hash[0] = (u8)((hash[0] & 0x7F) | 0x01);
    u8 body[4096];
    apk_buf b = apk_buf_make(body, (i64)sizeof body);
    apk_der_put(&b, 0x02, hash, 8);                                        // serialNumber (v1: no [0] version)
    apk_der_algorithm(&b, APK_OID_SHA256_WITH_RSA, (i64)sizeof APK_OID_SHA256_WITH_RSA);   // signature
    apk_der_name(&b, common_name);                                         // issuer
    static const char not_before[] = "260101000000Z", not_after[] = "20560101000000Z";
    apk_der_header(&b, 0x30, 2 + 13 + 2 + 15);                             // validity
    apk_der_put(&b, 0x17, (const u8*)not_before, 13);                     // UTCTime (before 2050)
    apk_der_put(&b, 0x18, (const u8*)not_after, 15);                      // GeneralizedTime (2050 and later)
    apk_der_name(&b, common_name);                                         // subject
    apk_put(&b, spki.data, spki.len);                                      // subjectPublicKeyInfo
    apk_buf tbs = apk_buf_make(tbs_memory, (i64)sizeof tbs_memory);
    apk_der_put(&tbs, 0x30, b.data, b.len);
    u8 digest[32];
    apk_sha256(tbs.data, tbs.len, digest);
    i64 k = (key->bits + 7) / 8;
    if (spki.overflow || b.overflow || tbs.overflow || !apk_rsa_sign_sha256(key, digest, signature)) return 0;
    apk_buf cert = apk_buf_make(cert_memory, (i64)sizeof cert_memory);
    apk_put(&cert, tbs.data, tbs.len);
    apk_der_algorithm(&cert, APK_OID_SHA256_WITH_RSA, (i64)sizeof APK_OID_SHA256_WITH_RSA);
    apk_der_header(&cert, 0x03, k + 1);
    apk_put_u8(&cert, 0x00);
    apk_put(&cert, signature, k);
    if (cert.overflow) return 0;
    apk_der_put(out, 0x30, cert.data, cert.len);
    return !out->overflow;
}

// ---------------------------------------------------------------- PEM (RFC 7468) and the key file
static const char APK_BASE64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void apk_pem_write(apk_buf* out, const char* label, const u8* der, i64 len) {
    apk_put(out, "-----BEGIN ", 11); apk_put(out, label, apk_cstr_len(label)); apk_put(out, "-----\n", 6);
    i32 column = 0;
    for (i64 i = 0; i < len; i += 3) {
        u32 v = (u32)der[i] << 16 | (i + 1 < len ? (u32)der[i + 1] << 8 : 0) | (i + 2 < len ? der[i + 2] : 0);
        char chars[4] = { APK_BASE64[v >> 18], APK_BASE64[(v >> 12) & 63], i + 1 < len ? APK_BASE64[(v >> 6) & 63] : '=', i + 2 < len ? APK_BASE64[v & 63] : '=' };
        apk_put(out, chars, 4);
        column += 4;
        if (column == 64) { apk_put_u8(out, '\n'); column = 0; }
    }
    if (column) apk_put_u8(out, '\n');
    apk_put(out, "-----END ", 9); apk_put(out, label, apk_cstr_len(label)); apk_put(out, "-----\n", 6);
}

static i32 apk_base64_value(u8 c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static b32 apk_starts_with(const u8* p, i64 len, const char* s) {
    i64 n = apk_cstr_len(s);
    return n <= len && bmf_memcmp(p, s, n) == 0;
}

// The DER inside the first PEM block whose label is `label`. 0 when there is none or it is malformed.
static b32 apk_pem_read(const u8* text, i64 len, const char* label, u8* der, i64 cap, i64* der_len) {
    for (i64 i = 0; i < len; i++) {
        if (!apk_starts_with(text + i, len - i, "-----BEGIN ")) continue;
        i64 at = i + 11, label_len = apk_cstr_len(label);
        if (!apk_starts_with(text + at, len - at, label) || !apk_starts_with(text + at + label_len, len - at - label_len, "-----")) continue;
        at += label_len + 5;
        u32 bits = 0;
        i32 bit_count = 0;
        i64 n = 0;
        b32 padding = 0;
        for (; at < len && text[at] != '-'; at++) {
            u8 c = text[at];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
            if (c == '=') { padding = 1; continue; }
            i32 v = apk_base64_value(c);
            if (v < 0 || padding) return 0;
            bits = bits << 6 | (u32)v;
            bit_count += 6;
            if (bit_count >= 8) {
                bit_count -= 8;
                if (n == cap) return 0;
                der[n++] = (u8)(bits >> bit_count);
            }
        }
        if (!apk_starts_with(text + at, len - at, "-----END ")) return 0;
        *der_len = n;
        return 1;
    }
    return 0;
}

void apk_key_write_pem(const apk_rsa_key* key, apk_buf* out) {
    u8 ints_memory[APK_BN_MAX * 4 * 6], rsa_memory[APK_BN_MAX * 4 * 6 + 64], pkcs8_memory[APK_BN_MAX * 4 * 6 + 128], alg_memory[32];
    apk_buf ints = apk_buf_make(ints_memory, (i64)sizeof ints_memory);
    apk_bn zero;
    apk_bn_from_u32(&zero, 0);
    const apk_bn* fields[9] = { &zero, &key->n, &key->e, &key->d, &key->p, &key->q, &key->dp, &key->dq, &key->qinv };
    for (i32 i = 0; i < 9; i++) apk_der_integer(&ints, fields[i]);
    apk_buf rsa = apk_buf_make(rsa_memory, (i64)sizeof rsa_memory);
    apk_der_put(&rsa, 0x30, ints.data, ints.len);                      // RSAPrivateKey
    apk_buf body = apk_buf_make(pkcs8_memory, (i64)sizeof pkcs8_memory);
    apk_der_integer(&body, &zero);                                     // version 0
    apk_buf alg = apk_buf_make(alg_memory, (i64)sizeof alg_memory);
    apk_der_algorithm(&alg, APK_OID_RSA_ENCRYPTION, (i64)sizeof APK_OID_RSA_ENCRYPTION);
    apk_put(&body, alg.data, alg.len);
    apk_der_put(&body, 0x04, rsa.data, rsa.len);                       // privateKey OCTET STRING
    u8 der_memory[APK_BN_MAX * 4 * 6 + 160];
    apk_buf der = apk_buf_make(der_memory, (i64)sizeof der_memory);
    apk_der_put(&der, 0x30, body.data, body.len);
    if (ints.overflow || rsa.overflow || body.overflow || der.overflow) { out->overflow = 1; return; }
    apk_pem_write(out, "PRIVATE KEY", der.data, der.len);
    bmf_memset(ints_memory, 0, (i64)sizeof ints_memory);   // private material does not stay on the stack
    bmf_memset(rsa_memory, 0, (i64)sizeof rsa_memory);
    bmf_memset(pkcs8_memory, 0, (i64)sizeof pkcs8_memory);
    bmf_memset(der_memory, 0, (i64)sizeof der_memory);
}

static b32 apk_key_read_rsa_private(const u8* data, i64 len, apk_rsa_key* key) {
    i64 at = 0, p = 0;
    apk_der seq;
    if (!apk_der_read(data, len, &at, &seq) || seq.tag != 0x30) return 0;
    apk_bn version;
    if (!apk_der_read_integer(seq.content, seq.len, &p, &version) || !apk_bn_is_zero(&version)) return 0;
    apk_bn* fields[8] = { &key->n, &key->e, &key->d, &key->p, &key->q, &key->dp, &key->dq, &key->qinv };
    for (i32 i = 0; i < 8; i++) if (!apk_der_read_integer(seq.content, seq.len, &p, fields[i])) return 0;
    key->bits = apk_bn_bits(&key->n);
    return 1;
}

b32 apk_key_read_pem(const u8* text, i64 len, apk_rsa_key* key, const char** why) {
    u8 der[8192];
    i64 der_len = 0;
    bmf_memset(key, 0, (i64)sizeof *key);
    b32 ok = 0;
    if (apk_pem_read(text, len, "PRIVATE KEY", der, (i64)sizeof der, &der_len)) {
        i64 at = 0, p = 0, alg_at = 0;
        apk_der seq, alg, oid, octets;
        apk_bn version;
        ok = apk_der_read(der, der_len, &at, &seq) && seq.tag == 0x30 &&
             apk_der_read_integer(seq.content, seq.len, &p, &version) && apk_bn_is_zero(&version) &&
             apk_der_read(seq.content, seq.len, &p, &alg) && alg.tag == 0x30 &&
             apk_der_read(alg.content, alg.len, &alg_at, &oid) && oid.tag == 0x06 &&
             oid.len == (i64)sizeof APK_OID_RSA_ENCRYPTION - 2 && bmf_memcmp(oid.content, APK_OID_RSA_ENCRYPTION + 2, oid.len) == 0 &&
             apk_der_read(seq.content, seq.len, &p, &octets) && octets.tag == 0x04 &&
             apk_key_read_rsa_private(octets.content, octets.len, key);
        if (!ok) *why = "a PRIVATE KEY block that is not an unencrypted PKCS #8 RSA key";
    } else if (apk_pem_read(text, len, "RSA PRIVATE KEY", der, (i64)sizeof der, &der_len)) {
        ok = apk_key_read_rsa_private(der, der_len, key);
        if (!ok) *why = "an RSA PRIVATE KEY block that is not a PKCS #1 key";
    } else {
        *why = "no PEM PRIVATE KEY or RSA PRIVATE KEY block (an encrypted key or a keystore cannot be read)";
    }
    bmf_memset(der, 0, (i64)sizeof der);
    if (ok && (key->bits < 1024 || key->bits > 4096)) { *why = "the key is not 1024..4096 bits"; ok = 0; }
    return ok;
}

// ================================================================ binary XML (AndroidManifest.xml)
enum {
    APK_RES_STRING_POOL = 0x0001, APK_RES_XML = 0x0003, APK_RES_XML_START_NAMESPACE = 0x0100, APK_RES_XML_END_NAMESPACE = 0x0101,
    APK_RES_XML_START_ELEMENT = 0x0102, APK_RES_XML_END_ELEMENT = 0x0103, APK_RES_XML_CDATA = 0x0104, APK_RES_XML_RESOURCE_MAP = 0x0180,
    APK_VALUE_REFERENCE = 0x01, APK_VALUE_STRING = 0x03, APK_VALUE_INT_DEC = 0x10, APK_VALUE_INT_HEX = 0x11, APK_VALUE_BOOL = 0x12,
    APK_STRING_POOL_UTF8 = 0x100,
};
static const char APK_ANDROID_NS[] = "http://schemas.android.com/apk/res/android";

typedef struct apk_xml_attr {
    u32 resource_id;      // 0: a plain attribute (no namespace), else android:<name>
    const char* name;
    u32 type;             // APK_VALUE_*
    const char* text;     // APK_VALUE_STRING
    u32 value;            // the others
} apk_xml_attr;

typedef struct apk_xml_element {
    i32 depth;
    const char* name;
    apk_xml_attr attrs[8];
    i32 attr_count;
} apk_xml_element;

enum { APK_XML_MAX_STRINGS = 96 };
typedef struct apk_xml_pool {
    const char* strings[APK_XML_MAX_STRINGS];
    u32 ids[APK_XML_MAX_STRINGS];   // resource ids of the first id_count strings
    i32 count, id_count;
} apk_xml_pool;

static u32 apk_xml_string(apk_xml_pool* pool, const char* s) {   // index of a plain string (deduplicated after the id names)
    for (i32 i = pool->id_count; i < pool->count; i++) if (apk_cstr_eq(pool->strings[i], s)) return (u32)i;
    if (pool->count == APK_XML_MAX_STRINGS) bmf_panic("apk: too many manifest strings");
    pool->strings[pool->count] = s;
    return (u32)pool->count++;
}

static u32 apk_xml_attr_name(const apk_xml_pool* pool, const apk_xml_attr* a) {
    for (i32 i = 0; i < pool->id_count; i++) if (pool->ids[i] == a->resource_id) return (u32)i;
    return 0xFFFFFFFFu;
}

static void apk_xml_write(const apk_xml_element* elements, i32 count, apk_buf* out) {
    // Sort each element's attributes: android: ones by resource id, then plain ones (as aapt2 does;
    // the framework's attribute lookup walks both lists in id order).
    apk_xml_element sorted[16];
    if (count > 16) bmf_panic("apk: too many manifest elements");
    for (i32 e = 0; e < count; e++) {
        sorted[e] = elements[e];
        apk_xml_attr* a = sorted[e].attrs;
        for (i32 i = 1; i < sorted[e].attr_count; i++) {
            apk_xml_attr x = a[i];
            u64 key = x.resource_id ? x.resource_id : 0x100000000ull;
            i32 j = i - 1;
            while (j >= 0 && (a[j].resource_id ? a[j].resource_id : 0x100000000ull) > key) { a[j + 1] = a[j]; j--; }
            a[j + 1] = x;
        }
    }
    // The string pool: the attribute names with resource ids first, in id order (the resource map
    // covers exactly them), then every other string in first-use order.
    apk_xml_pool pool;
    bmf_memset(&pool, 0, (i64)sizeof pool);
    for (i32 e = 0; e < count; e++) {
        for (i32 i = 0; i < sorted[e].attr_count; i++) {
            const apk_xml_attr* a = &sorted[e].attrs[i];
            if (!a->resource_id || apk_xml_attr_name(&pool, a) != 0xFFFFFFFFu) continue;
            i32 j = pool.id_count;
            while (j > 0 && pool.ids[j - 1] > a->resource_id) { pool.ids[j] = pool.ids[j - 1]; pool.strings[j] = pool.strings[j - 1]; j--; }
            pool.ids[j] = a->resource_id;
            pool.strings[j] = a->name;
            pool.id_count++;
            pool.count++;
        }
    }
    u32 prefix = apk_xml_string(&pool, "android"), uri = apk_xml_string(&pool, APK_ANDROID_NS);
    for (i32 e = 0; e < count; e++) {
        apk_xml_string(&pool, sorted[e].name);
        for (i32 i = 0; i < sorted[e].attr_count; i++) {
            const apk_xml_attr* a = &sorted[e].attrs[i];
            if (!a->resource_id) apk_xml_string(&pool, a->name);
            if (a->type == APK_VALUE_STRING) apk_xml_string(&pool, a->text);
        }
    }
    i64 start = out->len;
    apk_put_u16(out, APK_RES_XML); apk_put_u16(out, 8); apk_put_u32(out, 0);   // size patched below
    // String pool (UTF-16).
    i64 pool_start = out->len;
    u32 strings_start = 28 + 4 * (u32)pool.count;
    apk_put_u16(out, APK_RES_STRING_POOL); apk_put_u16(out, 28); apk_put_u32(out, 0);
    apk_put_u32(out, (u32)pool.count); apk_put_u32(out, 0); apk_put_u32(out, 0); apk_put_u32(out, strings_start); apk_put_u32(out, 0);
    u32 offset = 0;
    for (i32 i = 0; i < pool.count; i++) { apk_put_u32(out, offset); offset += 2 + 2 * (u32)apk_cstr_len(pool.strings[i]) + 2; }
    for (i32 i = 0; i < pool.count; i++) {
        i64 n = apk_cstr_len(pool.strings[i]);
        if (n > 0x7FFF) bmf_panic("apk: manifest string too long");
        apk_put_u16(out, (u32)n);
        for (i64 c = 0; c < n; c++) apk_put_u16(out, (u8)pool.strings[i][c]);   // ASCII only (checked by apk_build)
        apk_put_u16(out, 0);
    }
    while ((out->len - pool_start) % 4) apk_put_u8(out, 0);
    if (!out->overflow) apk_set_u32(out->data + pool_start + 4, (u32)(out->len - pool_start));
    // Resource map.
    apk_put_u16(out, APK_RES_XML_RESOURCE_MAP); apk_put_u16(out, 8); apk_put_u32(out, 8 + 4 * (u32)pool.id_count);
    for (i32 i = 0; i < pool.id_count; i++) apk_put_u32(out, pool.ids[i]);
    // Nodes.
    u32 line = 1;
    apk_put_u16(out, APK_RES_XML_START_NAMESPACE); apk_put_u16(out, 16); apk_put_u32(out, 24);
    apk_put_u32(out, line); apk_put_u32(out, 0xFFFFFFFFu); apk_put_u32(out, prefix); apk_put_u32(out, uri);
    i32 open[16];
    i32 open_count = 0;
    for (i32 e = 0; e <= count; e++) {
        i32 depth = e < count ? sorted[e].depth : 0;
        while (open_count > 0 && sorted[open[open_count - 1]].depth >= depth) {   // close what this element is not inside
            const apk_xml_element* c = &sorted[open[--open_count]];
            apk_put_u16(out, APK_RES_XML_END_ELEMENT); apk_put_u16(out, 16); apk_put_u32(out, 24);
            apk_put_u32(out, line++); apk_put_u32(out, 0xFFFFFFFFu); apk_put_u32(out, 0xFFFFFFFFu); apk_put_u32(out, apk_xml_string(&pool, c->name));
        }
        if (e == count) break;
        const apk_xml_element* x = &sorted[e];
        apk_put_u16(out, APK_RES_XML_START_ELEMENT); apk_put_u16(out, 16); apk_put_u32(out, 36 + 20 * (u32)x->attr_count);
        apk_put_u32(out, line++); apk_put_u32(out, 0xFFFFFFFFu);
        apk_put_u32(out, 0xFFFFFFFFu); apk_put_u32(out, apk_xml_string(&pool, x->name));
        apk_put_u16(out, 20); apk_put_u16(out, 20); apk_put_u16(out, (u32)x->attr_count);
        apk_put_u16(out, 0); apk_put_u16(out, 0); apk_put_u16(out, 0);   // id, class and style attribute indices: none
        for (i32 i = 0; i < x->attr_count; i++) {
            const apk_xml_attr* a = &x->attrs[i];
            u32 text = a->type == APK_VALUE_STRING ? apk_xml_string(&pool, a->text) : 0xFFFFFFFFu;
            apk_put_u32(out, a->resource_id ? uri : 0xFFFFFFFFu);
            apk_put_u32(out, a->resource_id ? apk_xml_attr_name(&pool, a) : apk_xml_string(&pool, a->name));
            apk_put_u32(out, text);                                     // raw value: the string, else none
            apk_put_u16(out, 8); apk_put_u8(out, 0); apk_put_u8(out, a->type);
            apk_put_u32(out, a->type == APK_VALUE_STRING ? text : a->value);
        }
        open[open_count++] = e;
    }
    apk_put_u16(out, APK_RES_XML_END_NAMESPACE); apk_put_u16(out, 16); apk_put_u32(out, 24);
    apk_put_u32(out, line); apk_put_u32(out, 0xFFFFFFFFu); apk_put_u32(out, prefix); apk_put_u32(out, uri);
    if (!out->overflow) apk_set_u32(out->data + start + 4, (u32)(out->len - start));
}

// android.R.attr ids (the framework's public resource ids).
enum {
    APK_ATTR_LABEL = 0x01010001, APK_ATTR_NAME = 0x01010003, APK_ATTR_HAS_CODE = 0x0101000c, APK_ATTR_DEBUGGABLE = 0x0101000f,
    APK_ATTR_EXPORTED = 0x01010010, APK_ATTR_CONFIG_CHANGES = 0x0101001f, APK_ATTR_VALUE = 0x01010024,
    APK_ATTR_MIN_SDK = 0x0101020c, APK_ATTR_VERSION_CODE = 0x0101021b, APK_ATTR_VERSION_NAME = 0x0101021c,
    APK_ATTR_TARGET_SDK = 0x01010270, APK_ATTR_EXTRACT_NATIVE_LIBS = 0x010104ea,
};
// configChanges handled by the activity instead of a restart: keyboard 0x10, keyboardHidden 0x20,
// navigation 0x40, orientation 0x80, screenLayout 0x100, uiMode 0x200, screenSize 0x400,
// smallestScreenSize 0x800, density 0x1000.
enum { APK_CONFIG_CHANGES = 0x1ff0 };

void apk_manifest_write(const apk_manifest_desc* d, apk_buf* out) {
    apk_xml_element e[9];
    bmf_memset(e, 0, (i64)sizeof e);
    apk_xml_element manifest = { 0, "manifest", { { 0, "package", APK_VALUE_STRING, d->package, 0 },
                                                   { APK_ATTR_VERSION_CODE, "versionCode", APK_VALUE_INT_DEC, 0, (u32)d->version_code },
                                                   { APK_ATTR_VERSION_NAME, "versionName", APK_VALUE_STRING, d->version_name, 0 } }, 3 };
    apk_xml_element uses_sdk = { 1, "uses-sdk", { { APK_ATTR_MIN_SDK, "minSdkVersion", APK_VALUE_INT_DEC, 0, (u32)d->min_sdk },
                                                  { APK_ATTR_TARGET_SDK, "targetSdkVersion", APK_VALUE_INT_DEC, 0, (u32)d->target_sdk } }, 2 };
    // android.permission.VIBRATE (task 3-32b: bmf_vibrate through Vibrator; a normal permission, granted at install).
    apk_xml_element permission = { 1, "uses-permission", { { APK_ATTR_NAME, "name", APK_VALUE_STRING, "android.permission.VIBRATE", 0 } }, 1 };
    apk_xml_element application = { 1, "application", { { APK_ATTR_LABEL, "label", APK_VALUE_STRING, d->label, 0 },
                                                         { APK_ATTR_HAS_CODE, "hasCode", APK_VALUE_BOOL, 0, 0 },
                                                         { APK_ATTR_DEBUGGABLE, "debuggable", APK_VALUE_BOOL, 0, d->debuggable ? 0xFFFFFFFFu : 0 },
                                                         { APK_ATTR_EXTRACT_NATIVE_LIBS, "extractNativeLibs", APK_VALUE_BOOL, 0, 0 } }, 4 };
    apk_xml_element activity = { 2, "activity", { { APK_ATTR_NAME, "name", APK_VALUE_STRING, "android.app.NativeActivity", 0 },
                                                  { APK_ATTR_LABEL, "label", APK_VALUE_STRING, d->label, 0 },
                                                  { APK_ATTR_EXPORTED, "exported", APK_VALUE_BOOL, 0, 0xFFFFFFFFu },
                                                  { APK_ATTR_CONFIG_CHANGES, "configChanges", APK_VALUE_INT_HEX, 0, APK_CONFIG_CHANGES } }, 4 };
    apk_xml_element meta = { 3, "meta-data", { { APK_ATTR_NAME, "name", APK_VALUE_STRING, "android.app.lib_name", 0 },
                                               { APK_ATTR_VALUE, "value", APK_VALUE_STRING, d->lib_name, 0 } }, 2 };
    apk_xml_element filter = { 3, "intent-filter", { { 0, 0, 0, 0, 0 } }, 0 };
    apk_xml_element action = { 4, "action", { { APK_ATTR_NAME, "name", APK_VALUE_STRING, "android.intent.action.MAIN", 0 } }, 1 };
    apk_xml_element category = { 4, "category", { { APK_ATTR_NAME, "name", APK_VALUE_STRING, "android.intent.category.LAUNCHER", 0 } }, 1 };
    e[0] = manifest; e[1] = uses_sdk; e[2] = permission; e[3] = application; e[4] = activity; e[5] = meta; e[6] = filter; e[7] = action; e[8] = category;
    apk_xml_write(e, 9, out);
}

// ---------------------------------------------------------------- the dumper
static void apk_text(apk_buf* t, const char* s) { apk_put(t, s, apk_cstr_len(s)); }
static void apk_text_hex(apk_buf* t, u32 v, i32 digits) {
    char s[8];
    for (i32 i = 0; i < digits; i++) s[i] = "0123456789abcdef"[(v >> (4 * (digits - 1 - i))) & 15];
    apk_put(t, s, digits);
}
static void apk_text_u32(apk_buf* t, u32 v) {
    char s[12];
    i32 n = 0;
    do { s[11 - n++] = (char)('0' + v % 10); v /= 10; } while (v);
    apk_put(t, s + 12 - n, n);
}

typedef struct apk_axml_strings {
    const u8* data;
    i64 len;
    u32 count;
    u32 strings_start;
    b32 utf8;
    const u8* offsets;
} apk_axml_strings;

// Appends string `index` (non-ASCII as \u escapes). 0 when the entry is malformed.
static b32 apk_axml_put_string(const apk_axml_strings* s, u32 index, apk_buf* t) {
    if (index >= s->count) return 0;
    i64 at = (i64)s->strings_start + apk_u32(s->offsets + 4 * (i64)index);
    if (s->utf8) {
        if (at + 4 > s->len) return 0;
        i64 skip = (s->data[at] & 0x80) ? 2 : 1;                     // UTF-16 length
        i64 n = s->data[at + skip];
        if (n & 0x80) { n = (n & 0x7F) << 8 | s->data[at + skip + 1]; skip++; }
        at += skip + 1;
        if (at + n + 1 > s->len || s->data[at + n] != 0) return 0;
        for (i64 i = 0; i < n; i++) apk_put_u8(t, s->data[at + i]);
        return 1;
    }
    if (at + 2 > s->len) return 0;
    i64 n = apk_u16(s->data + at);
    at += 2;
    if (n & 0x8000) { if (at + 2 > s->len) return 0; n = (n & 0x7FFF) << 16 | apk_u16(s->data + at); at += 2; }
    if (at + 2 * n + 2 > s->len || apk_u16(s->data + at + 2 * n) != 0) return 0;
    for (i64 i = 0; i < n; i++) {
        u32 c = apk_u16(s->data + at + 2 * i);
        if (c >= 0x20 && c < 0x7F && c != '"' && c != '\\') apk_put_u8(t, c);
        else { apk_text(t, "\\u"); apk_text_hex(t, c, 4); }
    }
    return 1;
}

b32 apk_axml_dump(const u8* data, i64 len, apk_buf* t, const char** why) {
    if (len < 8 || apk_u16(data) != APK_RES_XML || apk_u16(data + 2) != 8 || apk_u32(data + 4) != (u64)len) { *why = "not a binary XML file (header type, header size or total size)"; return 0; }
    apk_axml_strings s;
    bmf_memset(&s, 0, (i64)sizeof s);
    const u8* ids = 0;
    u32 id_count = 0;
    i32 depth = 0;
    u32 stack[32];
    i32 namespaces = 0;
    u32 ns_uri = 0xFFFFFFFFu;
    b32 have_strings = 0;
    for (i64 at = 8; at < len;) {
        if (at + 8 > len) { *why = "a truncated chunk header"; return 0; }
        u32 type = apk_u16(data + at), header = apk_u16(data + at + 2);
        i64 size = apk_u32(data + at + 4);
        if (size < 8 || header > size || at + size > len || (size % 4)) { *why = "a chunk size outside the file or not a multiple of 4"; return 0; }
        const u8* c = data + at;
        if (type == APK_RES_STRING_POOL) {
            if (have_strings || header != 28) { *why = "a second string pool or a bad pool header"; return 0; }
            s.data = c; s.len = size;
            s.count = apk_u32(c + 8);
            u32 styles = apk_u32(c + 12), flags = apk_u32(c + 16);
            s.strings_start = apk_u32(c + 20);
            s.utf8 = (flags & APK_STRING_POOL_UTF8) != 0;
            s.offsets = c + 28;
            if (styles || (i64)28 + 4 * (i64)s.count > size || s.strings_start < 28 + 4 * s.count || s.strings_start > size) { *why = "string pool counts or offsets outside the chunk"; return 0; }
            u8 scratch_memory[1024];
            for (u32 i = 0; i < s.count; i++) {
                apk_buf scratch = apk_buf_make(scratch_memory, (i64)sizeof scratch_memory);
                if (!apk_axml_put_string(&s, i, &scratch)) { *why = "a malformed string pool entry"; return 0; }
            }
            have_strings = 1;
        } else if (type == APK_RES_XML_RESOURCE_MAP) {
            if (header != 8 || !have_strings) { *why = "a resource map before the string pool or with a bad header"; return 0; }
            ids = c + 8;
            id_count = (u32)((size - 8) / 4);
            if (id_count > s.count) { *why = "more resource ids than strings"; return 0; }
        } else if (type >= APK_RES_XML_START_NAMESPACE && type <= APK_RES_XML_CDATA) {
            if (header != 16 || size < 24 || !have_strings) { *why = "an XML node with a bad header or before the string pool"; return 0; }
            const u8* x = c + 16;
            if (type == APK_RES_XML_START_NAMESPACE || type == APK_RES_XML_END_NAMESPACE) {
                u32 prefix = apk_u32(x), uri = apk_u32(x + 4);
                if (prefix >= s.count || uri >= s.count) { *why = "a namespace naming a string outside the pool"; return 0; }
                if (type == APK_RES_XML_START_NAMESPACE) {
                    apk_text(t, "N: "); apk_axml_put_string(&s, prefix, t); apk_text(t, "="); apk_axml_put_string(&s, uri, t); apk_text(t, "\n");
                    namespaces++;
                    ns_uri = uri;
                } else {
                    if (--namespaces < 0 || depth != 0) { *why = "a namespace end without its start or inside an element"; return 0; }
                }
            } else if (type == APK_RES_XML_START_ELEMENT) {
                if (size < 36) { *why = "a short start element"; return 0; }
                u32 ns = apk_u32(x), name = apk_u32(x + 4);
                u32 attr_start = apk_u16(x + 8), attr_size = apk_u16(x + 10), attr_count = apk_u16(x + 12);
                if (name >= s.count || (ns != 0xFFFFFFFFu && ns >= s.count)) { *why = "an element name outside the pool"; return 0; }
                if (attr_start != 20 || attr_size != 20 || 16 + 20 + 20 * (i64)attr_count != size) { *why = "an element's attribute layout is not 20-byte records filling the chunk"; return 0; }
                if (depth == 32) { *why = "elements nested deeper than 32"; return 0; }
                for (i32 i = 0; i < depth; i++) apk_text(t, "  ");
                apk_text(t, "E: "); apk_axml_put_string(&s, name, t); apk_text(t, "\n");
                stack[depth++] = name;
                u64 previous = 0;
                for (u32 a = 0; a < attr_count; a++) {
                    const u8* r = x + 20 + 20 * (i64)a;
                    u32 a_ns = apk_u32(r), a_name = apk_u32(r + 4), raw = apk_u32(r + 8);
                    u32 value_size = apk_u16(r + 12), res0 = r[14], value_type = r[15], value = apk_u32(r + 16);
                    if (a_name >= s.count || (a_ns != 0xFFFFFFFFu && a_ns >= s.count) || (raw != 0xFFFFFFFFu && raw >= s.count)) { *why = "an attribute naming a string outside the pool"; return 0; }
                    if (value_size != 8 || res0 != 0) { *why = "an attribute value that is not an 8-byte Res_value"; return 0; }
                    u32 resource_id = a_name < id_count ? apk_u32(ids + 4 * (i64)a_name) : 0;
                    if (a_ns != 0xFFFFFFFFu && a_ns != ns_uri) { *why = "an attribute in an undeclared namespace"; return 0; }
                    if ((a_ns != 0xFFFFFFFFu) != (resource_id != 0)) { *why = "an android: attribute without a resource id, or a plain one with one"; return 0; }
                    u64 order = resource_id ? resource_id : 0x100000000ull;
                    if (order < previous || (order == previous && resource_id)) { *why = "attributes not sorted by resource id (plain ones last)"; return 0; }
                    previous = order;
                    for (i32 i = 0; i < depth - 1; i++) apk_text(t, "  ");
                    apk_text(t, "  A: ");
                    if (a_ns != 0xFFFFFFFFu) apk_text(t, "android:");
                    apk_axml_put_string(&s, a_name, t);
                    if (resource_id) { apk_text(t, "(0x"); apk_text_hex(t, resource_id, 8); apk_text(t, ")"); }
                    apk_text(t, "=");
                    if (value_type == APK_VALUE_STRING) {
                        if (raw != value || value >= s.count) { *why = "a string attribute whose raw and typed values differ"; return 0; }
                        apk_text(t, "\""); apk_axml_put_string(&s, value, t); apk_text(t, "\"");
                    } else if (raw != 0xFFFFFFFFu) {
                        *why = "a typed attribute with a raw string"; return 0;
                    } else if (value_type == APK_VALUE_INT_DEC) {
                        apk_text_u32(t, value);
                    } else if (value_type == APK_VALUE_INT_HEX) {
                        apk_text(t, "0x"); apk_text_hex(t, value, 8);
                    } else if (value_type == APK_VALUE_BOOL) {
                        if (value != 0 && value != 0xFFFFFFFFu) { *why = "a boolean that is not 0 or -1"; return 0; }
                        apk_text(t, value ? "true" : "false");
                    } else if (value_type == APK_VALUE_REFERENCE) {
                        apk_text(t, "@0x"); apk_text_hex(t, value, 8);
                    } else {
                        *why = "an attribute value type other than string, int, hex, bool or reference"; return 0;
                    }
                    apk_text(t, "\n");
                }
            } else if (type == APK_RES_XML_END_ELEMENT) {
                u32 name = apk_u32(x + 4);
                if (depth == 0 || stack[depth - 1] != name) { *why = "an end element that does not match the open one"; return 0; }
                depth--;
            } else {
                *why = "character data in the manifest"; return 0;
            }
        } else {
            *why = "an unknown chunk type"; return 0;
        }
        at += size;
    }
    if (!have_strings || depth != 0 || namespaces != 0) { *why = "no string pool, or an element or namespace left open"; return 0; }
    if (t->overflow) { *why = "the dump does not fit its buffer"; return 0; }
    return 1;
}

// ================================================================ zip (stored entries only)
u32 apk_crc32(u32 crc, const u8* data, i64 len) {
    static u32 table[256];
    static b32 ready;
    if (!ready) {
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (i32 k = 0; k < 8; k++) c = c & 1u ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = 1;
    }
    crc = ~crc;
    for (i64 i = 0; i < len; i++) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

enum { APK_ZIP_LOCAL = 0x04034b50, APK_ZIP_CENTRAL = 0x02014b50, APK_ZIP_END = 0x06054b50, APK_ZIP_DOS_DATE = 0x0021, APK_ZIP_ALIGN_EXTRA = 0xD935, APK_ZIP_MAX_ENTRIES = 64 };

i64 apk_zip_write(const apk_zip_input* entries, i32 count, apk_buf* out) {
    out->len = 0;
    out->overflow = 0;
    if (count > APK_ZIP_MAX_ENTRIES) return -1;
    i64 header_offsets[APK_ZIP_MAX_ENTRIES];
    u32 crcs[APK_ZIP_MAX_ENTRIES];
    for (i32 i = 0; i < count; i++) {
        const apk_zip_input* e = &entries[i];
        i64 name_len = apk_cstr_len(e->name);
        if (name_len > 0xFFFF || e->size > 0xFFFFFFFFll || out->len > 0xFFFFFFFFll) return -1;
        header_offsets[i] = out->len;
        crcs[i] = apk_crc32(0, e->data, e->size);
        i64 data_offset = out->len + 30 + name_len;
        i64 extra = 0;
        if (e->align > 1 && data_offset % e->align) extra = 6 + (e->align - (data_offset + 6) % e->align) % e->align;
        apk_put_u32(out, APK_ZIP_LOCAL); apk_put_u16(out, 10); apk_put_u16(out, 0); apk_put_u16(out, 0);   // version 1.0, no flags, stored
        apk_put_u16(out, 0); apk_put_u16(out, APK_ZIP_DOS_DATE);                                          // 1980-01-01 00:00
        apk_put_u32(out, crcs[i]); apk_put_u32(out, (u32)e->size); apk_put_u32(out, (u32)e->size);
        apk_put_u16(out, (u32)name_len); apk_put_u16(out, (u32)extra);
        apk_put(out, e->name, name_len);
        if (extra) { apk_put_u16(out, APK_ZIP_ALIGN_EXTRA); apk_put_u16(out, (u32)(extra - 4)); apk_put_u16(out, (u32)e->align); apk_put_zeros(out, extra - 6); }
        apk_put(out, e->data, e->size);
    }
    i64 central = out->len;
    for (i32 i = 0; i < count; i++) {
        const apk_zip_input* e = &entries[i];
        i64 name_len = apk_cstr_len(e->name);
        apk_put_u32(out, APK_ZIP_CENTRAL); apk_put_u16(out, 10); apk_put_u16(out, 10); apk_put_u16(out, 0); apk_put_u16(out, 0);
        apk_put_u16(out, 0); apk_put_u16(out, APK_ZIP_DOS_DATE);
        apk_put_u32(out, crcs[i]); apk_put_u32(out, (u32)e->size); apk_put_u32(out, (u32)e->size);
        apk_put_u16(out, (u32)name_len); apk_put_u16(out, 0); apk_put_u16(out, 0);   // no extra, no comment
        apk_put_u16(out, 0); apk_put_u16(out, 0); apk_put_u32(out, 0);               // disk, internal and external attributes
        apk_put_u32(out, (u32)header_offsets[i]);
        apk_put(out, e->name, name_len);
    }
    i64 central_size = out->len - central;
    apk_put_u32(out, APK_ZIP_END); apk_put_u16(out, 0); apk_put_u16(out, 0);
    apk_put_u16(out, (u32)count); apk_put_u16(out, (u32)count);
    apk_put_u32(out, (u32)central_size); apk_put_u32(out, (u32)central); apk_put_u16(out, 0);
    return out->overflow ? -1 : central;
}

static b32 apk_zip_end(const u8* data, i64 len, apk_zip_info* info, const char** why) {
    if (len < 22 || apk_u32(data + len - 22) != APK_ZIP_END) { *why = "no zip end record in the last 22 bytes (a comment or not a zip)"; return 0; }
    const u8* end = data + len - 22;
    if (apk_u16(end + 4) || apk_u16(end + 6) || apk_u16(end + 8) != apk_u16(end + 10)) { *why = "a multi-disk zip"; return 0; }
    info->end_offset = len - 22;
    info->entry_count = (i32)apk_u16(end + 10);
    info->central_size = apk_u32(end + 12);
    info->central_offset = apk_u32(end + 16);
    if (info->central_offset + info->central_size != info->end_offset) { *why = "the central directory does not end at the end record"; return 0; }
    return 1;
}

b32 apk_zip_read(const u8* data, i64 len, apk_zip_entry* entries, i32 cap, apk_zip_info* info, const char** why) {
    if (!apk_zip_end(data, len, info, why)) return 0;
    if (info->entry_count > cap) { *why = "more zip entries than the caller's table"; return 0; }
    i64 data_limit = info->central_offset;   // entry data ends before the signing block, if any
    if (data_limit >= 24 && bmf_memcmp(data + data_limit - 16, "APK Sig Block 42", 16) == 0) {
        u64 size = apk_u64(data + data_limit - 24);
        if (size + 8 > (u64)data_limit) { *why = "an APK Signing Block larger than the file before it"; return 0; }
        data_limit -= (i64)size + 8;
    }
    i64 at = info->central_offset;
    for (i32 i = 0; i < info->entry_count; i++) {
        if (at + 46 > info->end_offset || apk_u32(data + at) != APK_ZIP_CENTRAL) { *why = "a central directory entry is truncated or has no signature"; return 0; }
        apk_zip_entry* e = &entries[i];
        bmf_memset(e, 0, (i64)sizeof *e);
        u32 flags = apk_u16(data + at + 8);
        e->method = apk_u16(data + at + 10);
        e->crc32 = apk_u32(data + at + 16);
        e->compressed = apk_u32(data + at + 20);
        e->size = apk_u32(data + at + 24);
        i64 name_len = apk_u16(data + at + 28), extra_len = apk_u16(data + at + 30), comment_len = apk_u16(data + at + 32);
        e->header_offset = apk_u32(data + at + 42);
        if (at + 46 + name_len + extra_len + comment_len > info->end_offset) { *why = "a central directory entry runs past the directory"; return 0; }
        if (name_len == 0 || name_len >= (i64)sizeof e->name) { *why = "an entry name that is empty or longer than 255 bytes"; return 0; }
        bmf_memcpy(e->name, data + at + 46, name_len);
        e->name[name_len] = 0;
        if (flags & 0x0009) { *why = "an encrypted entry or one with a data descriptor"; return 0; }
        if (e->method != 0 && e->method != 8) { *why = "a compression method other than stored or deflate"; return 0; }
        i64 h = e->header_offset;
        if (h + 30 > data_limit || apk_u32(data + h) != APK_ZIP_LOCAL) { *why = "a local header outside the entry area or without its signature"; return 0; }
        i64 local_name = apk_u16(data + h + 26), local_extra = apk_u16(data + h + 28);
        if (local_name != name_len || h + 30 + local_name > data_limit || bmf_memcmp(data + h + 30, e->name, name_len) != 0) { *why = "a local header whose name differs from the central directory"; return 0; }
        if (apk_u16(data + h + 8) != e->method || apk_u32(data + h + 14) != e->crc32 || apk_u32(data + h + 18) != (u64)e->compressed || apk_u32(data + h + 22) != (u64)e->size) {
            *why = "a local header whose method, CRC or sizes differ from the central directory"; return 0;
        }
        e->data_offset = h + 30 + local_name + local_extra;
        if (e->data_offset + e->compressed > data_limit) { *why = "entry data past the entry area"; return 0; }
        if (e->method == 0 && (e->compressed != e->size || apk_crc32(0, data + e->data_offset, e->size) != e->crc32)) { *why = "a stored entry whose CRC-32 or size is wrong"; return 0; }
        for (i32 k = 0; k < i; k++) if (apk_cstr_eq(entries[k].name, e->name)) { *why = "a duplicate entry name"; return 0; }
        at += 46 + name_len + extra_len + comment_len;
    }
    if (at != info->end_offset) { *why = "bytes after the last central directory entry"; return 0; }
    return 1;
}

// ================================================================ APK Signature Scheme v2
static const char APK_SIG_MAGIC[16] = { 'A', 'P', 'K', ' ', 'S', 'i', 'g', ' ', 'B', 'l', 'o', 'c', 'k', ' ', '4', '2' };
enum { APK_CHUNK = 1 << 20 };

static void apk_digest_chunks(apk_sha256_state* top, const u8* data, i64 len) {
    for (i64 at = 0; at < len; at += APK_CHUNK) {
        i64 n = len - at < APK_CHUNK ? len - at : APK_CHUNK;
        u8 prefix[5] = { 0xa5, (u8)n, (u8)(n >> 8), (u8)(n >> 16), (u8)(n >> 24) };
        apk_sha256_state h;
        u8 digest[32];
        apk_sha256_init(&h);
        apk_sha256_update(&h, prefix, 5);
        apk_sha256_update(&h, data + at, n);
        apk_sha256_final(&h, digest);
        apk_sha256_update(top, digest, 32);
    }
}

b32 apk_v2_content_digest(const u8* data, i64 len, i64 block_len, u8 out[32], const char** why) {
    apk_zip_info info;
    if (!apk_zip_end(data, len, &info, why)) return 0;
    i64 entries_end = info.central_offset - block_len;
    if (entries_end < 0) { *why = "a signing block larger than the entries"; return 0; }
    u8 end[22];
    bmf_memcpy(end, data + info.end_offset, 22);
    apk_set_u32(end + 16, (u32)entries_end);   // the directory offset as if there were no block
    i64 chunks = (entries_end + APK_CHUNK - 1) / APK_CHUNK + (info.central_size + APK_CHUNK - 1) / APK_CHUNK + 1;
    u8 prefix[5] = { 0x5a, (u8)chunks, (u8)(chunks >> 8), (u8)(chunks >> 16), (u8)(chunks >> 24) };
    apk_sha256_state top;
    apk_sha256_init(&top);
    apk_sha256_update(&top, prefix, 5);
    apk_digest_chunks(&top, data, entries_end);
    apk_digest_chunks(&top, data + info.central_offset, info.central_size);
    apk_digest_chunks(&top, end, 22);
    apk_sha256_final(&top, out);
    return 1;
}

b32 apk_sign_v2(const u8* zip, i64 zip_len, const apk_rsa_key* key, const u8* certificate, i64 certificate_len, apk_buf* out, const char** why) {
    apk_zip_info info;
    if (!apk_zip_end(zip, zip_len, &info, why)) return 0;
    if (info.central_offset >= 16 && bmf_memcmp(zip + info.central_offset - 16, APK_SIG_MAGIC, 16) == 0) { *why = "the zip is already signed"; return 0; }
    u8 digest[32];
    if (!apk_v2_content_digest(zip, zip_len, 0, digest, why)) return 0;
    // signed data: digests, certificates, additional attributes (none).
    u8 signed_memory[8192], public_memory[1200], value_memory[12288], signature[512];
    apk_buf sd = apk_buf_make(signed_memory, (i64)sizeof signed_memory);
    apk_put_u32(&sd, 4 + 4 + 4 + 32);                 // digests sequence
    apk_put_u32(&sd, 4 + 4 + 32);                     //   one digest
    apk_put_u32(&sd, APK_SIG_RSA_PKCS1_SHA256);
    apk_put_u32(&sd, 32);
    apk_put(&sd, digest, 32);
    apk_put_u32(&sd, 4 + (u32)certificate_len);       // certificates sequence
    apk_put_u32(&sd, (u32)certificate_len);
    apk_put(&sd, certificate, certificate_len);
    apk_put_u32(&sd, 0);                              // additional attributes: none
    apk_buf pk = apk_buf_make(public_memory, (i64)sizeof public_memory);
    apk_der_public_key(key, &pk);
    u8 signed_digest[32];
    apk_sha256(sd.data, sd.len, signed_digest);
    i64 k = (key->bits + 7) / 8;
    if (sd.overflow || pk.overflow) { *why = "the certificate is too large"; return 0; }
    if (!apk_rsa_sign_sha256(key, signed_digest, signature)) { *why = "the RSA signature failed its own check (a bad key)"; return 0; }
    // signer: signed data, signatures, public key; the v2 value: the sequence of one signer.
    u32 signer_len = 4 + (u32)sd.len + 4 + (4 + 4 + 4 + (u32)k) + 4 + (u32)pk.len;
    apk_buf v = apk_buf_make(value_memory, (i64)sizeof value_memory);
    apk_put_u32(&v, 4 + signer_len);
    apk_put_u32(&v, signer_len);
    apk_put_u32(&v, (u32)sd.len); apk_put(&v, sd.data, sd.len);
    apk_put_u32(&v, 4 + 4 + 4 + (u32)k);              // signatures sequence
    apk_put_u32(&v, 4 + 4 + (u32)k);                  //   one signature
    apk_put_u32(&v, APK_SIG_RSA_PKCS1_SHA256);
    apk_put_u32(&v, (u32)k); apk_put(&v, signature, k);
    apk_put_u32(&v, (u32)pk.len); apk_put(&v, pk.data, pk.len);
    if (v.overflow) { *why = "the signer does not fit"; return 0; }
    u64 block_size = 8 + 4 + (u64)v.len + 8 + 16;    // the size fields count everything but the first one
    out->len = 0;
    out->overflow = 0;
    apk_put(out, zip, info.central_offset);
    apk_put_u64(out, block_size);
    apk_put_u64(out, 4 + (u64)v.len);
    apk_put_u32(out, APK_SIG_V2_BLOCK_ID);
    apk_put(out, v.data, v.len);
    apk_put_u64(out, block_size);
    apk_put(out, APK_SIG_MAGIC, 16);
    i64 central = out->len;
    apk_put(out, zip + info.central_offset, info.central_size + 22);
    if (out->overflow) { *why = "the signed APK does not fit its buffer"; return 0; }
    apk_set_u32(out->data + out->len - 22 + 16, (u32)central);
    return 1;
}

// A length-prefixed (u32) field inside [*at, end). 0 when it does not fit.
static b32 apk_lp(const u8* data, i64* at, i64 end, const u8** out, i64* out_len) {
    if (*at + 4 > end) return 0;
    i64 n = apk_u32(data + *at);
    if (n > end - *at - 4) return 0;
    *out = data + *at + 4;
    *out_len = n;
    *at += 4 + n;
    return 1;
}

b32 apk_verify_v2(const u8* data, i64 len, apk_verify_info* info, const char** why) {
    bmf_memset(info, 0, (i64)sizeof *info);
    apk_zip_info zip;
    if (!apk_zip_end(data, len, &zip, why)) return 0;
    i64 central = zip.central_offset;
    if (central < 32 || bmf_memcmp(data + central - 16, APK_SIG_MAGIC, 16) != 0) { *why = "no APK Signing Block before the central directory (not v2-signed)"; return 0; }
    u64 size = apk_u64(data + central - 24);
    if (size < 32 || size + 8 > (u64)central) { *why = "an APK Signing Block size outside the file"; return 0; }
    i64 block = central - (i64)size - 8;
    if (apk_u64(data + block) != size) { *why = "the two APK Signing Block sizes differ"; return 0; }
    info->block_offset = block;
    info->block_size = (i64)size + 8;
    const u8* v2 = 0;
    i64 v2_len = 0;
    for (i64 at = block + 8; at < central - 24;) {
        if (at + 12 > central - 24) { *why = "a truncated ID-value pair in the signing block"; return 0; }
        u64 pair = apk_u64(data + at);
        if (pair < 4 || pair > (u64)(central - 24 - at - 8)) { *why = "an ID-value pair runs past the signing block"; return 0; }
        if (apk_u32(data + at + 8) == APK_SIG_V2_BLOCK_ID) { v2 = data + at + 12; v2_len = (i64)pair - 4; }
        at += 8 + (i64)pair;
    }
    if (!v2) { *why = "no v2 signature (ID 0x7109871a) in the signing block"; return 0; }
    u8 content_digest[32];
    if (!apk_v2_content_digest(data, len, info->block_size, content_digest, why)) return 0;
    i64 at = 0;
    const u8* signers;
    i64 signers_len;
    if (!apk_lp(v2, &at, v2_len, &signers, &signers_len) || at != v2_len) { *why = "the v2 value is not one signer sequence"; return 0; }
    for (i64 s_at = 0; s_at < signers_len;) {
        const u8 *signer, *signed_data, *signatures, *public_key;
        i64 signer_len, signed_len, signatures_len, public_len, p = 0;
        if (!apk_lp(signers, &s_at, signers_len, &signer, &signer_len)) { *why = "a truncated signer"; return 0; }
        if (!apk_lp(signer, &p, signer_len, &signed_data, &signed_len) || !apk_lp(signer, &p, signer_len, &signatures, &signatures_len) ||
            !apk_lp(signer, &p, signer_len, &public_key, &public_len)) { *why = "a signer without signed data, signatures and public key"; return 0; }
        apk_bn n, e;
        if (!apk_der_read_public_key(public_key, public_len, &n, &e)) { *why = "a signer public key that is not an RSA SubjectPublicKeyInfo"; return 0; }
        // Signatures: the supported one must verify.
        u32 signature_algorithms[8];
        i32 signature_count = 0;
        b32 verified = 0;
        for (i64 q = 0; q < signatures_len;) {
            const u8 *entry, *sig;
            i64 entry_len, sig_len, r = 4;
            if (!apk_lp(signatures, &q, signatures_len, &entry, &entry_len) || entry_len < 8 || !apk_lp(entry, &r, entry_len, &sig, &sig_len)) { *why = "a malformed signature record"; return 0; }
            u32 algorithm = apk_u32(entry);
            if (signature_count == 8) { *why = "more than 8 signatures in one signer"; return 0; }
            signature_algorithms[signature_count++] = algorithm;
            if (algorithm != APK_SIG_RSA_PKCS1_SHA256) continue;
            u8 signed_digest[32];
            apk_sha256(signed_data, signed_len, signed_digest);
            if (!apk_rsa_verify_sha256(&n, &e, signed_digest, sig, sig_len)) { *why = "the signature over the signed data does not verify with the signer's public key"; return 0; }
            verified = 1;
        }
        if (!verified) { *why = "no supported signature (RSASSA-PKCS1-v1_5 SHA-256, 0x0103) in a signer"; return 0; }
        // Signed data: digests (same algorithms as the signatures), certificates, attributes.
        const u8 *digests, *certificates, *attributes;
        i64 digests_len, certificates_len, attributes_len, d = 0;
        if (!apk_lp(signed_data, &d, signed_len, &digests, &digests_len) || !apk_lp(signed_data, &d, signed_len, &certificates, &certificates_len) ||
            !apk_lp(signed_data, &d, signed_len, &attributes, &attributes_len)) { *why = "signed data without digests, certificates and attributes"; return 0; }
        i32 digest_count = 0;
        b32 digest_ok = 0;
        for (i64 q = 0; q < digests_len;) {
            const u8 *entry, *digest;
            i64 entry_len, digest_len, r = 4;
            if (!apk_lp(digests, &q, digests_len, &entry, &entry_len) || entry_len < 8 || !apk_lp(entry, &r, entry_len, &digest, &digest_len)) { *why = "a malformed digest record"; return 0; }
            u32 algorithm = apk_u32(entry);
            if (digest_count >= signature_count || signature_algorithms[digest_count] != algorithm) { *why = "the digest algorithms differ from the signature algorithms"; return 0; }
            digest_count++;
            if (algorithm == APK_SIG_RSA_PKCS1_SHA256) {
                if (digest_len != 32 || bmf_memcmp(digest, content_digest, 32) != 0) { *why = "the APK content digest does not match (the APK changed after signing)"; return 0; }
                digest_ok = 1;
            }
        }
        if (digest_count != signature_count || !digest_ok) { *why = "the digest algorithms differ from the signature algorithms"; return 0; }
        const u8 *cert, *spki;
        i64 cert_len, spki_len, c = 0;
        if (!apk_lp(certificates, &c, certificates_len, &cert, &cert_len)) { *why = "a signer without a certificate"; return 0; }
        if (!apk_der_certificate_public_key(cert, cert_len, &spki, &spki_len)) { *why = "a certificate that is not X.509 DER"; return 0; }
        if (spki_len != public_len || bmf_memcmp(spki, public_key, spki_len) != 0) { *why = "the certificate's public key differs from the signer's"; return 0; }
        if (info->signers == 0) { apk_sha256(cert, cert_len, info->certificate_sha256); info->key_bits = apk_bn_bits(&n); }
        info->signers++;
    }
    if (info->signers == 0) { *why = "no signers"; return 0; }
    return 1;
}

// ================================================================ the APK step
static b32 apk_ascii(const char* s, b32 package) {
    if (!s || !s[0]) return 0;
    for (const char* c = s; *c; c++) {
        b32 letter = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z');
        b32 ok = package ? letter || (*c >= '0' && *c <= '9') || *c == '_' || *c == '.' : (*c >= 0x20 && *c < 0x7F);
        if (!ok) return 0;
        if (package && (c == s || c[-1] == '.') && !letter) return 0;   // each segment starts with a letter
    }
    return 1;
}

b32 apk_build(const apk_build_desc* d, apk_buf* scratch, apk_buf* out, const char** why) {
    if (!apk_ascii(d->manifest.package, 1) || !apk_ascii(d->manifest.label, 0) || !apk_ascii(d->manifest.lib_name, 1) || !apk_ascii(d->manifest.version_name, 0)) {
        *why = "the package (letters, digits, _ and . with each part starting with a letter), label, library and version names must be ASCII";
        return 0;
    }
    u8 manifest_memory[8192];
    apk_buf manifest = apk_buf_make(manifest_memory, (i64)sizeof manifest_memory);
    apk_manifest_write(&d->manifest, &manifest);
    if (manifest.overflow) { *why = "the manifest does not fit"; return 0; }
    char library_name[96];
    i64 name_len = apk_cstr_len(d->manifest.lib_name);
    if (name_len > 60) { *why = "the library name is longer than 60 bytes"; return 0; }
    bmf_memcpy(library_name, "lib/arm64-v8a/lib", 17);
    bmf_memcpy(library_name + 17, d->manifest.lib_name, name_len);
    bmf_memcpy(library_name + 17 + name_len, ".so", 4);
    apk_zip_input entries[3] = {
        { "AndroidManifest.xml", manifest.data, manifest.len, 4 },
        { library_name, d->library, d->library_size, 16384 },   // 16 KiB pages (the largest Android page size): loaded in place
        { "assets/game.pak", d->pak, d->pak_size, 4096 },       // mapped by AAsset_getBuffer
    };
    i32 count = d->pak ? 3 : 2;
    if (apk_zip_write(entries, count, scratch) < 0) { *why = "the unsigned zip does not fit its buffer"; return 0; }
    return apk_sign_v2(scratch->data, scratch->len, d->key, d->certificate, d->certificate_len, out, why);
}
