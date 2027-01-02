#define _POSIX_C_SOURCE 200809L

#include "unity.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/config.h"
#include "utils/secrets_crypto.h"

static const char *key_a =
    "000102030405060708090a0b0c0d0e0f"
    "101112131415161718191a1b1c1d1e1f";
static const char *key_b =
    "ffffffffffffffffffffffffffffffff"
    "ffffffffffffffffffffffffffffffff";
static const char *aad = "streams.onvif_password";

static char saved_key_file[MAX_PATH_LENGTH];
static char key_path[256];

void setUp(void) {
    memcpy(saved_key_file, g_config.secrets_key_file, sizeof(saved_key_file));
    snprintf(key_path, sizeof(key_path), "/tmp/lightnvr_secrets_test_%ld.key", (long)getpid());
    unlink(key_path);
    setenv("LIGHTNVR_SECRETS_KEY_HEX", key_a, 1);
}

void tearDown(void) {
    unsetenv("LIGHTNVR_SECRETS_KEY_HEX");
    memcpy(g_config.secrets_key_file, saved_key_file, sizeof(saved_key_file));
    unlink(key_path);
}

static void write_key_file(const char *contents, mode_t mode) {
    int fd = open(key_path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    TEST_ASSERT_TRUE(fd >= 0);
    ssize_t written = write(fd, contents, strlen(contents));
    TEST_ASSERT_EQUAL_INT((int)strlen(contents), (int)written);
    close(fd);
    /* Enforce the exact mode regardless of umask. */
    TEST_ASSERT_EQUAL_INT(0, chmod(key_path, mode));
}

static void use_file_key(const char *contents, mode_t mode) {
    unsetenv("LIGHTNVR_SECRETS_KEY_HEX");
    write_key_file(contents, mode);
    snprintf(g_config.secrets_key_file, sizeof(g_config.secrets_key_file), "%s", key_path);
}

static char key_with_newline[80];
static const char *key_with_trailing_newline(void) {
    snprintf(key_with_newline, sizeof(key_with_newline), "%s\n", key_a);
    return key_with_newline;
}

static void test_roundtrip_binary(void) {
    const uint8_t plaintext[] = "camera-password-123";
    uint8_t blob[256];
    size_t blob_len = sizeof(blob);
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt(blob, &blob_len, plaintext, sizeof(plaintext),
                                             aad, strlen(aad)));
    TEST_ASSERT_EQUAL_INT((int)(sizeof(plaintext) + SECRETS_CRYPTO_NONCE_SIZE + SECRETS_CRYPTO_TAG_SIZE),
                          (int)blob_len);

    uint8_t decrypted[256];
    size_t out_len = sizeof(decrypted);
    TEST_ASSERT_EQUAL_INT(0, secrets_decrypt(decrypted, &out_len, blob, blob_len,
                                             aad, strlen(aad)));
    TEST_ASSERT_EQUAL_INT((int)sizeof(plaintext), (int)out_len);
    TEST_ASSERT_EQUAL_MEMORY(plaintext, decrypted, sizeof(plaintext));
}

static void test_roundtrip_string(void) {
    const char *plaintext = "rtsp://user:p@ss@example.com:554/stream";
    char encrypted[512];
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt_string(encrypted, sizeof(encrypted), plaintext, aad));
    TEST_ASSERT_TRUE(secrets_is_encrypted(encrypted));
    TEST_ASSERT_TRUE(strncmp(encrypted, "enc:v1:", 7) == 0);
    /* The plaintext must not appear in the encoded output. */
    TEST_ASSERT_NULL(strstr(encrypted, "p@ss"));

    char decrypted[512];
    TEST_ASSERT_EQUAL_INT(0, secrets_decrypt_string(decrypted, sizeof(decrypted), encrypted, aad));
    TEST_ASSERT_EQUAL_STRING(plaintext, decrypted);
}

static void test_encrypted_string_size_helper(void) {
    size_t needed = secrets_encrypted_string_size(11);
    char buf[256];
    TEST_ASSERT_TRUE(needed <= sizeof(buf));
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt_string(buf, needed, "hello world", aad));
    TEST_ASSERT_EQUAL_INT((int)(strlen(buf) + 1), (int)needed);
}

static void test_wrong_key_decrypt_fails(void) {
    const char *plaintext = "topsecret";
    char encrypted[512];
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt_string(encrypted, sizeof(encrypted), plaintext, aad));

    setenv("LIGHTNVR_SECRETS_KEY_HEX", key_b, 1);
    char decrypted[512];
    TEST_ASSERT_EQUAL_INT(-1, secrets_decrypt_string(decrypted, sizeof(decrypted), encrypted, aad));
    /* Output buffer must be zeroed on failure. */
    for (size_t i = 0; i < sizeof(decrypted); ++i) {
        if (decrypted[i] != '\0') {
            TEST_FAIL_MESSAGE("decrypt output not zeroed on failure");
        }
    }
}

static void test_aad_mismatch_fails(void) {
    const char *plaintext = "topsecret";
    char encrypted[512];
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt_string(encrypted, sizeof(encrypted), plaintext, aad));
    char decrypted[512];
    TEST_ASSERT_EQUAL_INT(-1, secrets_decrypt_string(decrypted, sizeof(decrypted),
                                                     encrypted, "users.totp_secret"));
}

static void test_tampered_tag_fails(void) {
    uint8_t blob[256];
    size_t blob_len = sizeof(blob);
    const uint8_t plaintext[] = "tamper-me";
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt(blob, &blob_len, plaintext, sizeof(plaintext),
                                             aad, strlen(aad)));
    blob[blob_len - 1] ^= 0x01;
    uint8_t out[256];
    size_t out_len = sizeof(out);
    TEST_ASSERT_EQUAL_INT(-1, secrets_decrypt(out, &out_len, blob, blob_len, aad, strlen(aad)));
}

static void test_sentinel_detection(void) {
    TEST_ASSERT_EQUAL_INT(0, secrets_is_encrypted("plain-text-password"));
    TEST_ASSERT_EQUAL_INT(0, secrets_is_encrypted(""));
    TEST_ASSERT_EQUAL_INT(0, secrets_is_encrypted(NULL));
    TEST_ASSERT_EQUAL_INT(1, secrets_is_encrypted("enc:v1:AAAA"));
}

static void test_decrypt_string_rejects_non_sentinel(void) {
    char out[64];
    TEST_ASSERT_EQUAL_INT(-1, secrets_decrypt_string(out, sizeof(out), "not-encrypted", aad));
}

static void test_wrong_length_env_key_rejected(void) {
    setenv("LIGHTNVR_SECRETS_KEY_HEX", "abc123", 1);
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_env_key_ok());
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_available());

    config_t cfg = {0};
    load_default_config(&cfg);
    TEST_ASSERT_EQUAL_INT(-1, validate_config(&cfg));
    free(cfg.streams);
}

static void test_non_hex_env_key_rejected(void) {
    setenv("LIGHTNVR_SECRETS_KEY_HEX",
           "zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz", 1);
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_env_key_ok());
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_available());
}

static void test_valid_env_key_accepted_by_validate(void) {
    config_t cfg = {0};
    load_default_config(&cfg);
    /* key_a is set in setUp; validate_config must accept it. */
    TEST_ASSERT_EQUAL_INT(0, validate_config(&cfg));
    free(cfg.streams);
}

static void test_key_file_0600_accepted(void) {
    use_file_key(key_with_trailing_newline(), 0600);
    TEST_ASSERT_EQUAL_INT(1, secrets_crypto_available());
    char encrypted[512];
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt_string(encrypted, sizeof(encrypted), "secret", aad));
    char decrypted[512];
    TEST_ASSERT_EQUAL_INT(0, secrets_decrypt_string(decrypted, sizeof(decrypted), encrypted, aad));
    TEST_ASSERT_EQUAL_STRING("secret", decrypted);
}

static void test_key_file_0644_refused(void) {
    use_file_key(key_with_trailing_newline(), 0644);
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_available());
    char encrypted[512];
    TEST_ASSERT_EQUAL_INT(-1, secrets_encrypt_string(encrypted, sizeof(encrypted), "secret", aad));
}

static void test_key_file_0640_refused(void) {
    use_file_key(key_with_trailing_newline(), 0640);
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_available());
}

static void test_key_file_bad_content_refused(void) {
    use_file_key("tooshort\n", 0600);
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_available());
}

static void test_env_key_overrides_file(void) {
    /* File holds key_b but env holds key_a; env wins. */
    write_key_file(key_b, 0600);
    snprintf(g_config.secrets_key_file, sizeof(g_config.secrets_key_file), "%s", key_path);
    setenv("LIGHTNVR_SECRETS_KEY_HEX", key_a, 1);

    uint8_t fp_env[SECRETS_CRYPTO_FINGERPRINT_SIZE];
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_key_fingerprint(fp_env, sizeof(fp_env)));

    unsetenv("LIGHTNVR_SECRETS_KEY_HEX");
    uint8_t fp_file[SECRETS_CRYPTO_FINGERPRINT_SIZE];
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_key_fingerprint(fp_file, sizeof(fp_file)));

    TEST_ASSERT_NOT_EQUAL(0, memcmp(fp_env, fp_file, sizeof(fp_env)));
}

static void test_fingerprint_stable_and_distinct(void) {
    uint8_t fp1[SECRETS_CRYPTO_FINGERPRINT_SIZE];
    uint8_t fp2[SECRETS_CRYPTO_FINGERPRINT_SIZE];
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_key_fingerprint(fp1, sizeof(fp1)));
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_key_fingerprint(fp2, sizeof(fp2)));
    TEST_ASSERT_EQUAL_MEMORY(fp1, fp2, sizeof(fp1));
    /* Fingerprint must not equal the raw key bytes. */
    uint8_t raw_key[32];
    for (int i = 0; i < 32; i++) {
        raw_key[i] = (uint8_t)i;
    }
    TEST_ASSERT_NOT_EQUAL(0, memcmp(fp1, raw_key, 32));

    setenv("LIGHTNVR_SECRETS_KEY_HEX", key_b, 1);
    uint8_t fp3[SECRETS_CRYPTO_FINGERPRINT_SIZE];
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_key_fingerprint(fp3, sizeof(fp3)));
    TEST_ASSERT_NOT_EQUAL(0, memcmp(fp1, fp3, 32));
}

static void test_empty_plaintext_roundtrip(void) {
    char encrypted[512];
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt_string(encrypted, sizeof(encrypted), "", aad));
    char decrypted[512];
    TEST_ASSERT_EQUAL_INT(0, secrets_decrypt_string(decrypted, sizeof(decrypted), encrypted, aad));
    TEST_ASSERT_EQUAL_STRING("", decrypted);
}

static void test_binary_roundtrip_with_empty_aad(void) {
    const uint8_t plaintext[] = "no-aad";
    uint8_t blob[256];
    size_t blob_len = sizeof(blob);
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt(blob, &blob_len, plaintext, sizeof(plaintext), NULL, 0));
    uint8_t out[256];
    size_t out_len = sizeof(out);
    TEST_ASSERT_EQUAL_INT(0, secrets_decrypt(out, &out_len, blob, blob_len, NULL, 0));
    TEST_ASSERT_EQUAL_INT((int)sizeof(plaintext), (int)out_len);
    TEST_ASSERT_EQUAL_MEMORY(plaintext, out, sizeof(plaintext));
}

static void test_default_key_file_path(void) {
    config_t cfg = {0};
    load_default_config(&cfg);
    TEST_ASSERT_EQUAL_STRING("/etc/lightnvr/secrets.key", cfg.secrets_key_file);
    free(cfg.streams);
}


static void test_decrypt_if_encrypted_passthrough_plaintext(void) {
    char dst[64] = {0};
    TEST_ASSERT_EQUAL_INT(0, secrets_decrypt_if_encrypted(dst, sizeof(dst),
                                                          "plain-value", aad));
    TEST_ASSERT_EQUAL_STRING("plain-value", dst);

    /* empty plaintext passes through too */
    TEST_ASSERT_EQUAL_INT(0, secrets_decrypt_if_encrypted(dst, sizeof(dst), "", aad));
    TEST_ASSERT_EQUAL_STRING("", dst);
}

static void test_decrypt_if_encrypted_roundtrip(void) {
    char encrypted[256] = {0};
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt_string(encrypted, sizeof(encrypted),
                                                    "cam-password-1", aad));
    char dst[64] = {0};
    TEST_ASSERT_EQUAL_INT(0, secrets_decrypt_if_encrypted(dst, sizeof(dst),
                                                          encrypted, aad));
    TEST_ASSERT_EQUAL_STRING("cam-password-1", dst);
}

static void test_decrypt_if_encrypted_wrong_aad_fails_closed(void) {
    char encrypted[256] = {0};
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt_string(encrypted, sizeof(encrypted),
                                                    "cam-password-1", aad));
    char dst[64] = {"sentinel"};
    TEST_ASSERT_EQUAL_INT(-1, secrets_decrypt_if_encrypted(dst, sizeof(dst),
                                                           encrypted, "streams.url"));
    TEST_ASSERT_EQUAL_STRING("", dst);
}

static void test_decrypt_if_encrypted_fails_closed_without_key(void) {
    char encrypted[256] = {0};
    TEST_ASSERT_EQUAL_INT(0, secrets_encrypt_string(encrypted, sizeof(encrypted),
                                                    "cam-password-1", aad));
    unsetenv("LIGHTNVR_SECRETS_KEY_HEX");
    char dst[64] = {"sentinel"};
    TEST_ASSERT_EQUAL_INT(-1, secrets_decrypt_if_encrypted(dst, sizeof(dst),
                                                           encrypted, aad));
    TEST_ASSERT_EQUAL_STRING("", dst);
    setenv("LIGHTNVR_SECRETS_KEY_HEX", key_a, 1);
}

static void test_decrypt_if_encrypted_rejects_garbage(void) {
    char dst[64] = {"sentinel"};
    TEST_ASSERT_EQUAL_INT(-1, secrets_decrypt_if_encrypted(dst, sizeof(dst),
                                                           "enc:v1:not-valid-base64!!!", aad));
    TEST_ASSERT_EQUAL_STRING("", dst);
    TEST_ASSERT_EQUAL_INT(-1, secrets_decrypt_if_encrypted(dst, sizeof(dst), NULL, aad));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_roundtrip_binary);
    RUN_TEST(test_roundtrip_string);
    RUN_TEST(test_encrypted_string_size_helper);
    RUN_TEST(test_wrong_key_decrypt_fails);
    RUN_TEST(test_aad_mismatch_fails);
    RUN_TEST(test_tampered_tag_fails);
    RUN_TEST(test_sentinel_detection);
    RUN_TEST(test_decrypt_if_encrypted_passthrough_plaintext);
    RUN_TEST(test_decrypt_if_encrypted_roundtrip);
    RUN_TEST(test_decrypt_if_encrypted_wrong_aad_fails_closed);
    RUN_TEST(test_decrypt_if_encrypted_fails_closed_without_key);
    RUN_TEST(test_decrypt_if_encrypted_rejects_garbage);
    RUN_TEST(test_decrypt_string_rejects_non_sentinel);
    RUN_TEST(test_wrong_length_env_key_rejected);
    RUN_TEST(test_non_hex_env_key_rejected);
    RUN_TEST(test_valid_env_key_accepted_by_validate);
    RUN_TEST(test_key_file_0600_accepted);
    RUN_TEST(test_key_file_0644_refused);
    RUN_TEST(test_key_file_0640_refused);
    RUN_TEST(test_key_file_bad_content_refused);
    RUN_TEST(test_env_key_overrides_file);
    RUN_TEST(test_fingerprint_stable_and_distinct);
    RUN_TEST(test_empty_plaintext_roundtrip);
    RUN_TEST(test_binary_roundtrip_with_empty_aad);
    RUN_TEST(test_default_key_file_path);
    return UNITY_END();
}
