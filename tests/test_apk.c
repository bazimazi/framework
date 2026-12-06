// test_apk.c: tools/apk (tasks 3-30, 3-31; A-17 route B): SHA-256 against the FIPS 180-2
// examples, big integers and Miller-Rabin against known primes and composites, RSA PKCS #1 v1.5
// against a signature made by OpenSSL, key generation, the key file, the certificate, the binary
// XML manifest, the zip writer and reader, and the APK Signature Scheme v2 signer and verifier with
// every tampering a v2 verifier must catch.
//
// The OpenSSL vector below is NOT a published test vector: a throwaway 2048-bit test key and its
// RSASSA-PKCS1-v1_5 SHA-256 signature of the three bytes "abc", made on 2026-12-06 with OpenSSL
// 3.0.13 in WSL Ubuntu 24.04 (`openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048`,
// `openssl dgst -sha256 -sign`), the modulus and private exponent as `openssl rsa -text` printed
// them. PKCS #1 v1.5 signing is deterministic, so our signature must equal it byte for byte. The key
// signs nothing else and is not the project's debug key.
static const char APK_TEST_OPENSSL_PEM[] =
    "-----BEGIN PRIVATE KEY-----\n"
    "MIIEvQIBADANBgkqhkiG9w0BAQEFAASCBKcwggSjAgEAAoIBAQC6HMfCKXYwgNhW\n"
    "mZNvIcF79Q73BVIoWOOi5irw3/rwVM36oqVCPtjJpG1xP4j04hqBIbWAKbd24XCq\n"
    "V7vUdpySzL1gi5rnE9hgcNb5MGtS0hRA0gBluywVr8sEethXS6NcjLGN30No8VnV\n"
    "DQBt0z9BdLsa2oEtuP4aj+nFWZLlb6/5QFhXY+4bsI5VXNy5c0YaBnUakg9gBx44\n"
    "5ebEpH/65bXdT66etE7j/RCgwSg3jg7BIdIE/pcaoGcsiLgIAdNQqk/CAgcAHaOx\n"
    "6OGXln/0I4fm/yB3P/uZwJhxc82MTjGM0ZWvLDG12YIKp2shtUEqOg7oDzsit1Ac\n"
    "J3nYISEPAgMBAAECggEARQ+u9JasG92D6ca9VezBvny2G+XmkcBCYE1mu9FxbcMa\n"
    "WBoIlud5TIHudqqr6KsKSMa4ciGIyd1oEF3T/kgxW6wLzgqf5YWQsmDM9NUJzkbU\n"
    "ayVCLn3hIv8Dp9rp8qLHsO0oacviWMvOmOdlNFvCSkjFsXZJnyzZZgPnLGtLvkUq\n"
    "/2go8Umbxa9IRpBR05KA1kZgZsvWMlx2u9MEJlvIyhMzSv7yQhT++Suj4o/YXa0B\n"
    "ccVUDnFqZuhBo9ToqEF4HBLaGX0OOQFfECcT7rmdK1Xm5u9p2G2VE73nakk/Dtn4\n"
    "UcgksGy1FS+nKqVMUdWPRrIQYrYlKqM00v/AZFnxAQKBgQD7N+gz9vpVWTlzga0B\n"
    "wY/lsGOV5aVfAy65FDtH1UZNh6Qttkk+vIX7FUoXS0/6RQ9PT7PDm0oIb6AMJ+mX\n"
    "zWJC9D2h2MfROYC5euZfxvjxVhNX9xHzGCx8njVlGYDuAuMb9UaCT7QsOAp8mjk2\n"
    "OfZAzCYGIkAOvca2rucMZ4HVjwKBgQC9p6LmPjc/JG/nqHKDCh321Ol9Hd5UnAUX\n"
    "Ne7YT/j9yU/waER1Pcg08PUMvjJV5ruaCIs06WEXo30nqDj4HB2OAgK8f15ncL1x\n"
    "HBIDGJIQIOjzmX+grt1J2cYuJuBn2LyvlyNsoj8Q/5Bs7Kw9vF3cBBTdcmva1diH\n"
    "wr5ttmk8gQKBgQCSavpOVzN+TRucA8eHD37D+3N/aTJiVyODQZRvgJGSHG2HKwgz\n"
    "pYNdXQIq431Au8F5k1WNu1OB6TVaAGU4Ub9kkJ/fVc7YVfB9qnDc/8YWOvnZOipf\n"
    "CgbbtwYd36hykII3yFQJHVVAtIUALI8N2Oh6ycGbr5iwPtGzpesKIsXcZwKBgH90\n"
    "SDJpf2FM0HOjrYlI5Eg8X8m4p/C+hWFK2n++hvuvLazHtbIA2ipSAK0WqOc3z729\n"
    "nifp61kigvqCv/5ljqsfyMz63+uuRXHdRnGUMpzqMQN8ldvbiFWYJ+peMBM6AdwT\n"
    "OzhHdRCsX1gEWeCHVaCFkawcuETxz7m085rxqpmBAoGAf6PODrvVoP7R+oAwwyN8\n"
    "g1eI5IAaTFF3+/g4qNbIQg5tkhVzkBg1EgopFE2GDfIYqcSA4OTwtirDSvfqHY7I\n"
    "IPcA5sE99yEysLDNG0E2mI/tvmfhXK2zmENPpUozzfr0eM7GLT6ZwD1A/erXh50m\n"
    "CQYKIsOgCrcJzrfElNPRNLs=\n"
    "-----END PRIVATE KEY-----\n"
    ;
static const char APK_TEST_OPENSSL_MODULUS[] =
    "ba1cc7c229763080d85699936f21c17bf50ef705522858e3a2e62af0dffaf054cdfaa2a5423ed8c9a46d713f88f4e21a"
    "8121b58029b776e170aa57bbd4769c92ccbd608b9ae713d86070d6f9306b52d21440d20065bb2c15afcb047ad8574ba3"
    "5c8cb18ddf4368f159d50d006dd33f4174bb1ada812db8fe1a8fe9c55992e56faff940585763ee1bb08e555cdcb97346"
    "1a06751a920f60071e38e5e6c4a47ffae5b5dd4fae9eb44ee3fd10a0c128378e0ec121d204fe971aa0672c88b80801d3"
    "50aa4fc20207001da3b1e8e197967ff42387e6ff20773ffb99c0987173cd8c4e318cd195af2c31b5d9820aa76b21b541"
    "2a3a0ee80f3b22b7501c2779d821210f"
    ;
static const char APK_TEST_OPENSSL_D[] =
    "450faef496ac1bdd83e9c6bd55ecc1be7cb61be5e691c042604d66bbd1716dc31a581a0896e7794c81ee76aaabe8ab0a"
    "48c6b8722188c9dd68105dd3fe48315bac0bce0a9fe58590b260ccf4d509ce46d46b25422e7de122ff03a7dae9f2a2c7"
    "b0ed2869cbe258cbce98e765345bc24a48c5b176499f2cd96603e72c6b4bbe452aff6828f1499bc5af48469051d39280"
    "d6466066cbd6325c76bbd304265bc8ca13334afef24214fef92ba3e28fd85dad0171c5540e716a66e841a3d4e8a84178"
    "1c12da197d0e39015f102713eeb99d2b55e6e6ef69d86d9513bde76a493f0ed9f851c824b06cb5152fa72aa54c51d58f"
    "46b21062b6252aa334d2ffc06459f101"
    ;
static const char APK_TEST_OPENSSL_SIGNATURE[] =
    "1e6aece7a9bff0c98182261600f2c040f4ecbe337aad110a5da8ad602ddc61e7ee304b59643f52ed7de9af975fb16719"
    "f14edd28c5bbcf6c815a2a167186da2be23220df500a884b95cd4b1045a21613329d2be909c487cfc4ec1deaeafdc085"
    "0d51de304df5bd50774abcc81acf63d0bc0021799c4f8304cb694185c69d60cb43a23c763c630f404ca0b9245b801dd2"
    "31708f75834004f94b02b20cd55e96b0db403bd5cd74a99188872f73666e4103ef85129c9c952f9ac856baefbb8eb05b"
    "5c30cb478190250617864b3c3b8ee36529cd7caa927ef767b70659ae6e9219fe89a30b29df1793abbdf811d3a1a5eda3"
    "eb62e35e4f783fe1c46c4d4e956b5b63"
    ;

static i32 apk_test_hex(const char* hex, u8* out, i32 cap) {   // hex text to bytes; returns the byte count
    i32 n = 0;
    for (const char* c = hex; c[0] && c[1] && n < cap; c += 2) {
        i32 v = 0;
        for (i32 k = 0; k < 2; k++) {
            char x = c[k];
            v = v * 16 + (x >= 'a' ? x - 'a' + 10 : x >= 'A' ? x - 'A' + 10 : x - '0');
        }
        out[n++] = (u8)v;
    }
    return n;
}

static b32 apk_test_sha_is(const void* data, i64 len, const char* hex) {
    u8 digest[32], expected[32];
    apk_sha256(data, len, digest);
    apk_test_hex(hex, expected, 32);
    return bmf_memcmp(digest, expected, 32) == 0;
}

// FIPS 180-2 appendix B (one block, two blocks, one million 'a'), the empty message, and the
// 896-bit message of NIST's SHA-2 examples.
static void test_apk_sha256(bmf_test* t) {
    bmf_check(t, apk_test_sha_is("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), __FILE__, __LINE__, "SHA-256(\"abc\")");
    bmf_check(t, apk_test_sha_is("", 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"), __FILE__, __LINE__, "SHA-256(\"\")");
    static const char two[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    bmf_check(t, apk_test_sha_is(two, (i64)sizeof two - 1, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"), __FILE__, __LINE__, "SHA-256 of the 448-bit message");
    static const char four[] = "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu";
    bmf_check(t, apk_test_sha_is(four, (i64)sizeof four - 1, "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1"), __FILE__, __LINE__, "SHA-256 of the 896-bit message");
    // One million 'a', fed in pieces of 1..199 bytes (every block-boundary case of update).
    static u8 a[1000000];
    bmf_memset(a, 'a', (i64)sizeof a);
    apk_sha256_state h;
    apk_sha256_init(&h);
    i64 at = 0;
    for (i64 piece = 1; at < (i64)sizeof a; piece = piece % 199 + 1) {
        i64 n = (i64)sizeof a - at < piece ? (i64)sizeof a - at : piece;
        apk_sha256_update(&h, a + at, n);
        at += n;
    }
    u8 digest[32], expected[32];
    apk_sha256_final(&h, digest);
    apk_test_hex("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", expected, 32);
    bmf_check_eq_mem(t, digest, expected, 32, __FILE__, __LINE__, "SHA-256 of one million 'a' in pieces");
    bmf_check(t, apk_test_sha_is(a, (i64)sizeof a, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"), __FILE__, __LINE__, "SHA-256 of one million 'a' at once");
}

static void apk_test_mersenne(apk_bn* r, i32 p) {   // 2^p - 1
    u8 bytes[96];
    i32 len = (p + 7) / 8;
    bmf_memset(bytes, 0xFF, len);
    i32 top_bits = p - 8 * (len - 1);
    bytes[0] = (u8)((1u << top_bits) - 1);
    apk_bn_from_bytes(r, bytes, len);
}

static void test_apk_bignum(bmf_test* t) {
    apk_random random;
    u8 seed[32];
    bmf_memset(seed, 7, 32);
    apk_random_init(&random, seed);
    // Division: q m + r = a with r < m for random sizes; a value round-trips through bytes.
    i32 failures = 0;
    for (i32 i = 0; i < 200; i++) {
        u8 bytes_a[200], bytes_m[100];
        u8 size_bytes[2];
        apk_random_bytes(&random, size_bytes, 2);
        i32 len_a = 1 + size_bytes[0] % 200, len_m = 1 + size_bytes[1] % 100;
        apk_random_bytes(&random, bytes_a, len_a);
        apk_random_bytes(&random, bytes_m, len_m);
        bytes_m[len_m - 1] |= 1;
        apk_bn a, m, q, r, check;
        apk_bn_from_bytes(&a, bytes_a, len_a);
        apk_bn_from_bytes(&m, bytes_m, len_m);
        apk_bn_divmod(&q, &r, &a, &m);
        apk_bn_mul(&check, &q, &m);
        apk_bn_add(&check, &check, &r);
        u8 round_trip[200];
        b32 fits = apk_bn_to_bytes(&a, round_trip, len_a);
        if (apk_bn_cmp(&check, &a) != 0 || apk_bn_cmp(&r, &m) >= 0 || !fits || bmf_memcmp(round_trip, bytes_a, len_a) != 0) failures++;
    }
    bmf_check_eq_i64(t, failures, 0, __FILE__, __LINE__, "q m + r = a with r < m, and the byte round trip, for 200 random pairs");
    // Exponentiation: 2^10 mod 1001 = 23; Fermat on M127: 3^(M127 - 1) = 1; 7^M89 = 7 mod M89.
    apk_bn base, exponent, modulus, r, expected;
    apk_bn_from_u32(&base, 2);
    apk_bn_from_u32(&exponent, 10);
    apk_bn_from_u32(&modulus, 1001);
    apk_bn_modexp(&r, &base, &exponent, &modulus);
    apk_bn_from_u32(&expected, 23);
    bmf_check(t, apk_bn_cmp(&r, &expected) == 0, __FILE__, __LINE__, "2^10 mod 1001 = 23");
    apk_test_mersenne(&modulus, 127);
    apk_bn_from_u32(&base, 3);
    apk_bn_sub_u32(&exponent, &modulus, 1);
    apk_bn_modexp(&r, &base, &exponent, &modulus);
    bmf_check(t, apk_bn_is_u32(&r, 1), __FILE__, __LINE__, "3^(M127 - 1) = 1 mod M127");
    apk_test_mersenne(&modulus, 89);
    apk_bn_from_u32(&base, 7);
    apk_bn_modexp(&r, &base, &modulus, &modulus);
    bmf_check(t, apk_bn_is_u32(&r, 7), __FILE__, __LINE__, "7^M89 = 7 mod M89");
    // Primes: the Mersenne primes M61, M89, M107, M127, M521, M607 and small primes around the
    // end of the trial-division table; composites: Carmichael numbers 561, 41041, 825265, 2047 =
    // 23 * 89, M67 (Cole: 193707721 * 761838257287), F7 = 2^128 + 1, M61 * M89.
    static const i32 mersenne_primes[6] = { 61, 89, 107, 127, 521, 607 };
    for (i32 i = 0; i < 6; i++) {
        apk_test_mersenne(&r, mersenne_primes[i]);
        char message[64];
        bmf_fmt_buf(message, (i32)sizeof message, "M%i is prime", mersenne_primes[i]);
        bmf_check(t, apk_bn_probably_prime(&r, 8, &random), __FILE__, __LINE__, message);
    }
    static const u32 small_primes[8] = { 2, 3, 1999, 2003, 2011, 2017, 1000003, 2147483647 };
    for (i32 i = 0; i < 8; i++) {
        apk_bn_from_u32(&r, small_primes[i]);
        bmf_check(t, apk_bn_probably_prime(&r, 8, &random), __FILE__, __LINE__, "a small prime");
    }
    static const u32 composites[7] = { 0, 1, 4, 561, 41041, 825265, 2047 };
    for (i32 i = 0; i < 7; i++) {
        apk_bn_from_u32(&r, composites[i]);
        bmf_check(t, !apk_bn_probably_prime(&r, 8, &random), __FILE__, __LINE__, "a small composite");
    }
    apk_bn_from_u32(&r, 2003u * 2011u);   // two primes above the trial-division table: Miller-Rabin decides
    bmf_check(t, !apk_bn_probably_prime(&r, 8, &random), __FILE__, __LINE__, "2003 * 2011 is composite");
    apk_test_mersenne(&r, 67);
    bmf_check(t, !apk_bn_probably_prime(&r, 8, &random), __FILE__, __LINE__, "M67 is composite (Cole)");
    apk_bn f7, m61, m89, product;
    apk_test_mersenne(&f7, 128);
    apk_bn_add_u32(&f7, &f7, 2);   // 2^128 + 1
    bmf_check(t, !apk_bn_probably_prime(&f7, 8, &random), __FILE__, __LINE__, "F7 = 2^128 + 1 is composite");
    apk_test_mersenne(&m61, 61);
    apk_test_mersenne(&m89, 89);
    apk_bn_mul(&product, &m61, &m89);
    bmf_check(t, !apk_bn_probably_prime(&product, 8, &random), __FILE__, __LINE__, "M61 * M89 is composite");
    // The private exponent from small primes (the textbook p = 61, q = 53, e = 17): lambda =
    // lcm(60, 52) = 780, d = 17^-1 mod 780 = 413, qinv = 53^-1 mod 61 = 38.
    apk_rsa_key key;
    bmf_memset(&key, 0, (i64)sizeof key);
    apk_bn_from_u32(&key.p, 61);
    apk_bn_from_u32(&key.q, 53);
    apk_bn_from_u32(&key.e, 17);
    bmf_check(t, apk_rsa_complete(&key), __FILE__, __LINE__, "d from p = 61, q = 53, e = 17");
    bmf_check(t, apk_bn_is_u32(&key.d, 413), __FILE__, __LINE__, "d = 413 (17^-1 mod lcm(60, 52))");
    bmf_check(t, apk_bn_is_u32(&key.qinv, 38), __FILE__, __LINE__, "qinv = 53^-1 mod 61 = 38");
}

static void apk_test_openssl_key(apk_rsa_key* key, const char** why) {
    apk_key_read_pem((const u8*)APK_TEST_OPENSSL_PEM, (i64)sizeof APK_TEST_OPENSSL_PEM - 1, key, why);
}

static void test_apk_rsa_openssl(bmf_test* t) {
    apk_rsa_key key;
    const char* why = "";
    apk_test_openssl_key(&key, &why);
    bmf_check(t, key.bits == 2048, __FILE__, __LINE__, why);
    u8 modulus[256], d[256], expected[256], signature[256], digest[32];
    apk_test_hex(APK_TEST_OPENSSL_MODULUS, modulus, 256);
    apk_test_hex(APK_TEST_OPENSSL_D, d, 256);
    apk_test_hex(APK_TEST_OPENSSL_SIGNATURE, expected, 256);
    apk_bn n, private_exponent;
    apk_bn_from_bytes(&n, modulus, 256);
    apk_bn_from_bytes(&private_exponent, d, 256);
    bmf_check(t, apk_bn_cmp(&n, &key.n) == 0, __FILE__, __LINE__, "the PKCS #8 reader gives OpenSSL's modulus");
    bmf_check(t, apk_bn_cmp(&private_exponent, &key.d) == 0, __FILE__, __LINE__, "the PKCS #8 reader gives OpenSSL's private exponent");
    apk_random random;
    u8 seed[32];
    bmf_memset(seed, 3, 32);
    apk_random_init(&random, seed);
    b32 passed_check = apk_rsa_check(&key, &random, &why);   // evaluated before `why` is read (argument order)
    bmf_check(t, passed_check, __FILE__, __LINE__, why);
    // Our d, dp, dq, qinv from OpenSSL's p and q (OpenSSL 3 also takes e^-1 mod lcm(p-1, q-1)).
    apk_rsa_key ours = key;
    bmf_check(t, apk_rsa_complete(&ours), __FILE__, __LINE__, "d from OpenSSL's primes");
    bmf_check(t, apk_bn_cmp(&ours.d, &key.d) == 0 && apk_bn_cmp(&ours.dp, &key.dp) == 0 && apk_bn_cmp(&ours.dq, &key.dq) == 0 && apk_bn_cmp(&ours.qinv, &key.qinv) == 0,
              __FILE__, __LINE__, "d, dp, dq and qinv from p and q equal OpenSSL's");
    apk_sha256("abc", 3, digest);
    bmf_check(t, apk_rsa_sign_sha256(&key, digest, signature), __FILE__, __LINE__, "sign");
    bmf_check_eq_mem(t, signature, expected, 256, __FILE__, __LINE__, "the PKCS #1 v1.5 signature of \"abc\" equals OpenSSL's");
    bmf_check(t, apk_rsa_verify_sha256(&key.n, &key.e, digest, expected, 256), __FILE__, __LINE__, "OpenSSL's signature verifies");
    i32 accepted = 0;
    for (i32 bit = 0; bit < 2048; bit += 97) {
        u8 bad[256];
        bmf_memcpy(bad, expected, 256);
        bad[bit / 8] ^= (u8)(1u << (bit % 8));
        accepted += apk_rsa_verify_sha256(&key.n, &key.e, digest, bad, 256);
    }
    bmf_check_eq_i64(t, accepted, 0, __FILE__, __LINE__, "a signature with one bit flipped (22 positions) is rejected");
    u8 other_digest[32];
    apk_sha256("abd", 3, other_digest);
    bmf_check(t, !apk_rsa_verify_sha256(&key.n, &key.e, other_digest, expected, 256), __FILE__, __LINE__, "the signature of \"abc\" does not verify \"abd\"");
    bmf_check(t, !apk_rsa_verify_sha256(&key.n, &key.e, digest, expected, 255), __FILE__, __LINE__, "a short signature is rejected");
}

static void test_apk_rsa_generate(bmf_test* t) {
    apk_random random;
    u8 seed[32];
    for (i32 i = 0; i < 32; i++) seed[i] = (u8)i;
    apk_random_init(&random, seed);
    apk_rsa_key key;
    i64 start = bmf_platform_time_ns();
    b32 made = apk_rsa_generate(&key, 2048, &random);
    i64 made_ns = bmf_platform_time_ns() - start;
    bmf_check(t, made && key.bits == 2048 && apk_bn_bits(&key.p) == 1024 && apk_bn_bits(&key.q) == 1024, __FILE__, __LINE__, "a 2048-bit key from two 1024-bit primes");
    const char* why = "";
    b32 passed_check = apk_rsa_check(&key, &random, &why);   // evaluated before `why` is read (argument order)
    bmf_check(t, passed_check, __FILE__, __LINE__, why);
    bmf_check(t, apk_bn_is_u32(&key.e, 65537), __FILE__, __LINE__, "e = 65537");
    u8 digest[32], signature[256];
    apk_sha256("bmf", 3, digest);
    bmf_check(t, apk_rsa_sign_sha256(&key, digest, signature), __FILE__, __LINE__, "the new key signs");
    bmf_check(t, apk_rsa_verify_sha256(&key.n, &key.e, digest, signature, 256), __FILE__, __LINE__, "and verifies");
    // The same seed gives the same key (key generation is a function of the random stream).
    apk_random again;
    apk_random_init(&again, seed);
    apk_rsa_key key2;
    apk_rsa_generate(&key2, 2048, &again);
    bmf_check(t, apk_bn_cmp(&key.n, &key2.n) == 0 && apk_bn_cmp(&key.d, &key2.d) == 0, __FILE__, __LINE__, "the same seed gives the same key");
    bmf_check(t, !apk_rsa_generate(&key2, 1000, &random) && !apk_rsa_generate(&key2, 8192, &random), __FILE__, __LINE__, "sizes outside 1024..4096 or not a multiple of 64 are refused");
    apk_rsa_key broken = key;
    apk_bn_add_u32(&broken.d, &broken.d, 2);
    bmf_check(t, !apk_rsa_check(&broken, &random, &why), __FILE__, __LINE__, "a changed d fails the check");
    broken = key;
    apk_bn_add_u32(&broken.qinv, &broken.qinv, 1);
    bmf_check(t, !apk_rsa_check(&broken, &random, &why), __FILE__, __LINE__, "a changed qinv fails the check");
    char note[128];
    bmf_fmt_buf(note, (i32)sizeof note, "2048-bit key in %.1f ms (this build's flags)", (f64)made_ns / 1e6);
    bmf_test_note(t, note);
}

static void test_apk_key_and_certificate(bmf_test* t) {
    apk_rsa_key key, back;
    const char* why = "";
    apk_test_openssl_key(&key, &why);
    // PEM round trip (PKCS #8): byte-identical to OpenSSL's file of the same key.
    static u8 pem_memory[8192];
    apk_buf pem = apk_buf_make(pem_memory, (i64)sizeof pem_memory);
    apk_key_write_pem(&key, &pem);
    b32 passed_check = !pem.overflow && apk_key_read_pem(pem.data, pem.len, &back, &why);   // evaluated before `why` is read (argument order)
    bmf_check(t, passed_check, __FILE__, __LINE__, why);
    bmf_check(t, apk_bn_cmp(&back.n, &key.n) == 0 && apk_bn_cmp(&back.d, &key.d) == 0 && apk_bn_cmp(&back.qinv, &key.qinv) == 0 && back.bits == 2048,
              __FILE__, __LINE__, "the written key reads back equal");
    bmf_check_eq_i64(t, pem.len, (i64)sizeof APK_TEST_OPENSSL_PEM - 1, __FILE__, __LINE__, "PEM length equals OpenSSL's");
    bmf_check_eq_mem(t, pem.data, APK_TEST_OPENSSL_PEM, (i64)sizeof APK_TEST_OPENSSL_PEM - 1, __FILE__, __LINE__, "our PKCS #8 PEM of OpenSSL's key is byte-identical to OpenSSL's file");
    static const char encrypted[] = "-----BEGIN ENCRYPTED PRIVATE KEY-----\nAAAA\n-----END ENCRYPTED PRIVATE KEY-----\n";
    bmf_check(t, !apk_key_read_pem((const u8*)encrypted, (i64)sizeof encrypted - 1, &back, &why), __FILE__, __LINE__, "an encrypted key is refused");
    // Certificate: its public key is the key's, its self-signature verifies, it is deterministic.
    static u8 cert_memory[4096], cert2_memory[4096], spki_memory[1024];
    apk_buf cert = apk_buf_make(cert_memory, (i64)sizeof cert_memory);
    apk_buf cert2 = apk_buf_make(cert2_memory, (i64)sizeof cert2_memory);
    bmf_check(t, apk_x509_self_signed(&key, "bmf test", &cert) && apk_x509_self_signed(&key, "bmf test", &cert2), __FILE__, __LINE__, "certificate");
    bmf_check(t, cert.len == cert2.len && bmf_memcmp(cert.data, cert2.data, cert.len) == 0, __FILE__, __LINE__, "the certificate is deterministic");
    const u8* spki = 0;
    i64 spki_len = 0;
    apk_buf expected_spki = apk_buf_make(spki_memory, (i64)sizeof spki_memory);
    apk_der_public_key(&key, &expected_spki);
    bmf_check_eq_i64(t, expected_spki.len, 294, __FILE__, __LINE__, "a 2048-bit SubjectPublicKeyInfo is 294 bytes");
    bmf_check(t, apk_der_certificate_public_key(cert.data, cert.len, &spki, &spki_len), __FILE__, __LINE__, "the certificate's public key is found");
    bmf_check(t, spki_len == expected_spki.len && bmf_memcmp(spki, expected_spki.data, spki_len) == 0, __FILE__, __LINE__, "and equals the key's SubjectPublicKeyInfo");
    apk_bn n, e;
    bmf_check(t, apk_der_read_public_key(spki, spki_len, &n, &e) && apk_bn_cmp(&n, &key.n) == 0 && apk_bn_is_u32(&e, 65537), __FILE__, __LINE__, "the SubjectPublicKeyInfo reads back n and e");
    // Self-signature: Certificate { tbs, algorithm, BIT STRING { 0, signature } }.
    i64 at = 0, inner = 0;
    apk_der whole, tbs, algorithm, bits;
    b32 parsed = apk_der_read(cert.data, cert.len, &at, &whole);
    i64 tbs_start = inner;
    parsed = parsed && apk_der_read(whole.content, whole.len, &inner, &tbs);
    i64 tbs_len = inner - tbs_start;
    parsed = parsed && apk_der_read(whole.content, whole.len, &inner, &algorithm) && apk_der_read(whole.content, whole.len, &inner, &bits) && bits.tag == 0x03 && bits.len == 257;
    u8 digest[32];
    bmf_memset(digest, 0, 32);
    if (parsed) apk_sha256(whole.content + tbs_start, tbs_len, digest);
    bmf_check(t, parsed && apk_rsa_verify_sha256(&key.n, &key.e, digest, bits.content + 1, 256), __FILE__, __LINE__, "the certificate's self-signature verifies");
}

static const char APK_TEST_MANIFEST_DUMP[] =
    "N: android=http://schemas.android.com/apk/res/android\n"
    "E: manifest\n"
    "  A: android:versionCode(0x0101021b)=1\n"
    "  A: android:versionName(0x0101021c)=\"1.0\"\n"
    "  A: package=\"org.bmf.hello\"\n"
    "  E: uses-sdk\n"
    "    A: android:minSdkVersion(0x0101020c)=26\n"
    "    A: android:targetSdkVersion(0x01010270)=34\n"
    "  E: uses-permission\n"
    "    A: android:name(0x01010003)=\"android.permission.VIBRATE\"\n"
    "  E: application\n"
    "    A: android:label(0x01010001)=\"hello\"\n"
    "    A: android:hasCode(0x0101000c)=false\n"
    "    A: android:debuggable(0x0101000f)=true\n"
    "    A: android:extractNativeLibs(0x010104ea)=false\n"
    "    E: activity\n"
    "      A: android:label(0x01010001)=\"hello\"\n"
    "      A: android:name(0x01010003)=\"android.app.NativeActivity\"\n"
    "      A: android:exported(0x01010010)=true\n"
    "      A: android:configChanges(0x0101001f)=0x00001ff0\n"
    "      E: meta-data\n"
    "        A: android:name(0x01010003)=\"android.app.lib_name\"\n"
    "        A: android:value(0x01010024)=\"bmf\"\n"
    "      E: intent-filter\n"
    "        E: action\n"
    "          A: android:name(0x01010003)=\"android.intent.action.MAIN\"\n"
    "        E: category\n"
    "          A: android:name(0x01010003)=\"android.intent.category.LAUNCHER\"\n";

static apk_manifest_desc apk_test_manifest_desc(void) {
    apk_manifest_desc d = { "org.bmf.hello", "hello", "bmf", 1, "1.0", 26, 34, 1 };
    return d;
}

static void test_apk_manifest(bmf_test* t) {
    static u8 xml_memory[8192], text_memory[8192], bad[8192];
    apk_buf xml = apk_buf_make(xml_memory, (i64)sizeof xml_memory);
    apk_manifest_desc d = apk_test_manifest_desc();
    apk_manifest_write(&d, &xml);
    apk_buf text = apk_buf_make(text_memory, (i64)sizeof text_memory - 1);
    const char* why = "";
    b32 passed_check = !xml.overflow && apk_axml_dump(xml.data, xml.len, &text, &why);   // evaluated before `why` is read (argument order)
    bmf_check(t, passed_check, __FILE__, __LINE__, why);
    text.data[text.len] = 0;
    bmf_check(t, bmf_cstr_eq((const char*)text.data, APK_TEST_MANIFEST_DUMP), __FILE__, __LINE__, (const char*)text.data);
    // Layout facts: a UTF-16 string pool right after the 8-byte header, then the resource map
    // holding the 12 android: attribute names (versionCode, versionName, minSdkVersion,
    // targetSdkVersion, label, hasCode, debuggable, extractNativeLibs, name, exported,
    // configChanges, value).
    bmf_check(t, apk_u16(xml.data + 8) == 0x0001 && apk_u16(xml.data + 10) == 28 && (apk_u32(xml.data + 24) & 0x100) == 0, __FILE__, __LINE__, "a UTF-16 string pool first");
    i64 map = 8 + apk_u32(xml.data + 12);
    bmf_check(t, apk_u16(xml.data + map) == 0x0180 && apk_u32(xml.data + map + 4) == 8 + 4 * 12, __FILE__, __LINE__, "a resource map of the 12 android: attribute names");
    u32 previous = 0;
    b32 ascending = 1;
    for (i64 i = 0; i < 12; i++) { u32 id = apk_u32(xml.data + map + 8 + 4 * i); ascending &= id > previous; previous = id; }
    bmf_check(t, ascending, __FILE__, __LINE__, "the resource map is in ascending id order");
    // Corruptions the dumper must catch.
    struct { i64 at; u8 value; const char* what; } cases[] = {
        { 4, 0x00, "total size" },
        { map + 4, 0xFF, "resource map size" },
        { 8 + 8, 0xFF, "string count" },
    };
    for (i32 i = 0; i < (i32)(sizeof cases / sizeof cases[0]); i++) {
        bmf_memcpy(bad, xml.data, xml.len);
        bad[cases[i].at] = cases[i].value;
        apk_buf scratch = apk_buf_make(text_memory, (i64)sizeof text_memory);
        bmf_check(t, !apk_axml_dump(bad, xml.len, &scratch, &why), __FILE__, __LINE__, cases[i].what);
    }
    // Attribute order: the first two attributes of <application> (4 attributes) swapped.
    bmf_memcpy(bad, xml.data, xml.len);
    i64 found = -1;
    for (i64 at = map; at + 36 <= xml.len && found < 0; at += 4) {
        if (apk_u16(bad + at) == 0x0102 && apk_u16(bad + at + 2) == 16 && apk_u32(bad + at + 4) == 36 + 4 * 20 && apk_u16(bad + at + 28) == 4) found = at;
    }
    if (found >= 0) {
        u8 first[20];
        bmf_memcpy(first, bad + found + 36, 20);
        bmf_memcpy(bad + found + 36, bad + found + 56, 20);
        bmf_memcpy(bad + found + 56, first, 20);
    }
    apk_buf scratch = apk_buf_make(text_memory, (i64)sizeof text_memory);
    b32 dumped = apk_axml_dump(bad, xml.len, &scratch, &why);
    bmf_check(t, found >= 0 && !dumped && bmf_cstr_eq(why, "attributes not sorted by resource id (plain ones last)"), __FILE__, __LINE__, "swapped attributes are reported");
}

static void test_apk_zip(bmf_test* t) {
    static u8 data_a[1000], data_b[70000], zip_memory[200000], bad[200000];
    for (i32 i = 0; i < 1000; i++) data_a[i] = (u8)(i * 7);
    for (i32 i = 0; i < 70000; i++) data_b[i] = (u8)(i * 13 + 1);
    apk_zip_input inputs[3] = { { "AndroidManifest.xml", data_a, 1000, 4 }, { "lib/arm64-v8a/libbmf.so", data_b, 70000, 16384 }, { "assets/game.pak", data_a, 0, 4096 } };
    apk_buf zip = apk_buf_make(zip_memory, (i64)sizeof zip_memory);
    i64 central = apk_zip_write(inputs, 3, &zip);
    apk_zip_entry entries[4];
    apk_zip_info info;
    const char* why = "";
    b32 read = central > 0 && apk_zip_read(zip.data, zip.len, entries, 4, &info, &why);
    bmf_check(t, read, __FILE__, __LINE__, why);
    bmf_check(t, read && info.entry_count == 3, __FILE__, __LINE__, "3 entries");
    if (!read || info.entry_count != 3) return;
    for (i32 i = 0; i < 3; i++) {
        bmf_check(t, bmf_cstr_eq(entries[i].name, inputs[i].name) && entries[i].method == 0 && entries[i].size == inputs[i].size, __FILE__, __LINE__, "name, stored, size");
        bmf_check_eq_i64(t, entries[i].data_offset % inputs[i].align, 0, __FILE__, __LINE__, "data aligned as asked");
        bmf_check(t, inputs[i].size == 0 || bmf_memcmp(zip.data + entries[i].data_offset, inputs[i].data, inputs[i].size) == 0, __FILE__, __LINE__, "data");
    }
    // The 0xD935 alignment extra field (as apksigner writes it) on the library entry.
    i64 h = entries[1].header_offset, extra = apk_u16(zip.data + h + 28);
    bmf_check(t, extra >= 6 && apk_u16(zip.data + h + 30 + 23) == 0xD935 && apk_u16(zip.data + h + 30 + 23 + 4) == 16384, __FILE__, __LINE__, "the alignment extra field");
    // Damage the reader must catch.
    struct { i64 at; const char* expect; } cases[] = {
        { entries[1].data_offset + 5, "a stored entry whose CRC-32 or size is wrong" },
        { entries[0].header_offset + 30, "a local header whose name differs from the central directory" },
        { zip.len - 22 + 16, "the central directory does not end at the end record" },
        { central, "a central directory entry is truncated or has no signature" },
    };
    for (i32 i = 0; i < (i32)(sizeof cases / sizeof cases[0]); i++) {
        bmf_memcpy(bad, zip.data, zip.len);
        bad[cases[i].at] ^= 0x20;
        b32 damaged_read = apk_zip_read(bad, zip.len, entries, 4, &info, &why);
        bmf_check(t, !damaged_read && bmf_cstr_eq(why, cases[i].expect), __FILE__, __LINE__, cases[i].expect);
    }
}

// A signed APK with `library_size` bytes of library (deterministic content), OpenSSL's test key.
static u8 apk_test_library[2600000], apk_test_scratch[2700000], apk_test_apk[2700000], apk_test_bad[2700000], apk_test_first[2700000];

static i64 apk_test_build(bmf_test* t, i64 library_size, const apk_rsa_key* key, i64* unsigned_len) {
    for (i64 i = 0; i < library_size; i++) apk_test_library[i] = (u8)(i * 31 + (i >> 11));
    static u8 cert_memory[4096];
    apk_buf cert = apk_buf_make(cert_memory, (i64)sizeof cert_memory);
    apk_x509_self_signed(key, "bmf test", &cert);
    static const u8 pak[100] = { 'B', 'M', 'F', 'P' };
    apk_build_desc d = { apk_test_manifest_desc(), apk_test_library, library_size, pak, 100, key, cert.data, cert.len };
    apk_buf scratch = apk_buf_make(apk_test_scratch, (i64)sizeof apk_test_scratch);
    apk_buf out = apk_buf_make(apk_test_apk, (i64)sizeof apk_test_apk);
    const char* why = "";
    b32 passed_check = apk_build(&d, &scratch, &out, &why);   // evaluated before `why` is read (argument order)
    bmf_check(t, passed_check, __FILE__, __LINE__, why);
    *unsigned_len = scratch.len;
    return out.len;
}

// The v2 content digest computed a second way (whole sections, one-shot hashes of copied chunks,
// the counts written by hand), so a wrong range in apk_v2_content_digest shows here even though the
// signer and the verifier share it.
static u8 apk_test_chunk[5 + (1 << 20)], apk_test_top[5 + 32 * 64];

static void apk_test_v2_digest(const u8* apk, i64 len, i64 block, i64 central, u8 out[32]) {
    u8 end[22];
    bmf_memcpy(end, apk + len - 22, 22);
    for (i32 i = 0; i < 4; i++) end[16 + i] = (u8)(block >> (8 * i));
    const u8* sections[3] = { apk, apk + central, end };
    i64 sizes[3] = { block, len - 22 - central, 22 };
    i64 count = 0;
    for (i32 s = 0; s < 3; s++) {
        for (i64 at = 0; at < sizes[s]; at += 1 << 20) {
            i64 n = sizes[s] - at < (1 << 20) ? sizes[s] - at : (1 << 20);
            apk_test_chunk[0] = 0xa5;
            for (i32 i = 0; i < 4; i++) apk_test_chunk[1 + i] = (u8)(n >> (8 * i));
            bmf_memcpy(apk_test_chunk + 5, sections[s] + at, n);
            apk_sha256(apk_test_chunk, 5 + n, apk_test_top + 5 + 32 * count);
            count++;
        }
    }
    apk_test_top[0] = 0x5a;
    for (i32 i = 0; i < 4; i++) apk_test_top[1 + i] = (u8)(count >> (8 * i));
    apk_sha256(apk_test_top, 5 + 32 * count, out);
}

static void test_apk_sign_v2(bmf_test* t) {
    apk_rsa_key key;
    const char* why = "";
    apk_test_openssl_key(&key, &why);
    i64 unsigned_len = 0;
    i64 len = apk_test_build(t, 2500000, &key, &unsigned_len);   // three 1 MiB chunks in the first section
    apk_verify_info info;
    b32 passed_check = apk_verify_v2(apk_test_apk, len, &info, &why);   // evaluated before `why` is read (argument order)
    bmf_check(t, passed_check, __FILE__, __LINE__, why);
    bmf_check(t, info.signers == 1 && info.key_bits == 2048, __FILE__, __LINE__, "one 2048-bit signer");
    apk_zip_entry entries[4];
    apk_zip_info zip;
    b32 listed = apk_zip_read(apk_test_apk, len, entries, 4, &zip, &why);
    bmf_check(t, listed, __FILE__, __LINE__, why);
    if (!listed) return;
    bmf_check(t, zip.entry_count == 3 && bmf_cstr_eq(entries[1].name, "lib/arm64-v8a/libbmf.so") && entries[1].data_offset % 16384 == 0 &&
                 bmf_cstr_eq(entries[2].name, "assets/game.pak") && entries[2].data_offset % 4096 == 0, __FILE__, __LINE__, "the signed APK lists the library at 16 KiB and the pak at 4 KiB");
    bmf_check(t, info.block_offset + info.block_size == zip.central_offset && unsigned_len + info.block_size == len, __FILE__, __LINE__, "the signing block sits right before the central directory");
    // The signed digest (block + 8 size + 8 pair length + 4 id + 4 signers + 4 signer + 4 signed
    // data + 4 digests + 4 digest record + 4 algorithm + 4 length) equals the digest computed here.
    u8 independent[32];
    apk_test_v2_digest(apk_test_apk, len, info.block_offset, zip.central_offset, independent);
    bmf_check_eq_mem(t, apk_test_apk + info.block_offset + 48, independent, 32, __FILE__, __LINE__, "the signed content digest equals an independent computation");
    // Deterministic: the same inputs give the same bytes.
    bmf_memcpy(apk_test_first, apk_test_apk, len);
    i64 len2 = apk_test_build(t, 2500000, &key, &unsigned_len);
    bmf_check(t, len2 == len && bmf_memcmp(apk_test_first, apk_test_apk, len) == 0, __FILE__, __LINE__, "the same inputs give a byte-identical APK");
    // Tampering a v2 verifier must catch. Layout of the block's signer (offsets from the block):
    // 8 size, 8 pair length, 4 id, 4 signers, 4 signer, 4 signed data, 4 digests, 4 digest, 4 alg,
    // 4 length, 32 digest, 4 certificates, 4 certificate, the certificate; at the end: 4 + 294
    // public key, 8 size, 16 magic.
    i64 central = zip.central_offset;
    i64 certificate = info.block_offset + 8 + 8 + 4 + 4 + 4 + 4 + 4 + 4 + 4 + 4 + 32 + 4 + 4;
    i64 public_key = central - 24 - 294;
    struct { i64 at; const char* expect; } cases[] = {
        { entries[1].data_offset + 2000000, "the APK content digest does not match (the APK changed after signing)" },   // library, third chunk
        { entries[0].data_offset + 10, "the APK content digest does not match (the APK changed after signing)" },        // manifest, first chunk
        { central + 16, "the APK content digest does not match (the APK changed after signing)" },                       // central directory (a CRC)
        { len - 22 + 20, "the APK content digest does not match (the APK changed after signing)" },                      // end record (comment length)
        { certificate + 100, "the signature over the signed data does not verify with the signer's public key" },        // inside the signed certificate
        { public_key - 5, "the signature over the signed data does not verify with the signer's public key" },           // the signature's last byte
        { public_key + 100, "the signature over the signed data does not verify with the signer's public key" },         // inside the public key's modulus
        { info.block_offset + 2, "the two APK Signing Block sizes differ" },
        { central - 3, "no APK Signing Block before the central directory (not v2-signed)" },                            // the magic
    };
    for (i32 i = 0; i < (i32)(sizeof cases / sizeof cases[0]); i++) {
        bmf_memcpy(apk_test_bad, apk_test_first, len);
        apk_test_bad[cases[i].at] ^= 0x01;
        b32 verified = apk_verify_v2(apk_test_bad, len, &info, &why);
        char message[320];
        bmf_fmt_buf(message, (i32)sizeof message, "case %i: expected \"%s\", got \"%s\"", i, cases[i].expect, verified ? "verified" : why);
        bmf_check(t, !verified && bmf_cstr_eq(why, cases[i].expect), __FILE__, __LINE__, message);
    }
    // Signing twice is refused; the unsigned zip does not verify.
    static u8 cert_memory[4096];
    apk_buf out = apk_buf_make(apk_test_bad, (i64)sizeof apk_test_bad);
    apk_buf cert = apk_buf_make(cert_memory, (i64)sizeof cert_memory);
    apk_x509_self_signed(&key, "bmf test", &cert);
    bmf_check(t, !apk_sign_v2(apk_test_first, len, &key, cert.data, cert.len, &out, &why) && bmf_cstr_eq(why, "the zip is already signed"), __FILE__, __LINE__, "signing twice is refused");
    bmf_check(t, !apk_verify_v2(apk_test_scratch, unsigned_len, &info, &why), __FILE__, __LINE__, "the unsigned zip does not verify");
    // Another key's certificate with this key's signature: the public keys differ.
    apk_random random;
    u8 seed[32];
    bmf_memset(seed, 9, 32);
    apk_random_init(&random, seed);
    apk_rsa_key other;
    apk_rsa_generate(&other, 1024, &random);
    apk_buf other_cert = apk_buf_make(cert_memory, (i64)sizeof cert_memory);
    apk_x509_self_signed(&other, "other", &other_cert);
    out = apk_buf_make(apk_test_bad, (i64)sizeof apk_test_bad);
    b32 signed_ok = apk_sign_v2(apk_test_scratch, unsigned_len, &key, other_cert.data, other_cert.len, &out, &why);
    b32 verified = signed_ok && apk_verify_v2(out.data, out.len, &info, &why);
    bmf_check(t, signed_ok && !verified && bmf_cstr_eq(why, "the certificate's public key differs from the signer's"), __FILE__, __LINE__, "a foreign certificate is reported");
}
