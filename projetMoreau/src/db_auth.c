#include "db_auth.h"

#include <ctype.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>


#define SALT_BYTES 16
#define HASH_BYTES 32
#define PBKDF2_ITERATIONS 100000
#define STORED_HASH_MAX 256

static void bytes_to_hex(const unsigned char *in, size_t len, char *out) {
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < len; ++i) {
        out[i * 2]     = hex[(in[i] >> 4) & 0x0F];
        out[i * 2 + 1] = hex[in[i] & 0x0F];
    }
    out[len * 2] = '\0';
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static bool hex_to_bytes(const char *hex, size_t expected_len, unsigned char *out) {
    if (!hex || strlen(hex) != expected_len * 2) {
        return false;
    }
    for (size_t i = 0; i < expected_len; ++i) {
        int hi = hex_val(hex[i * 2]);
        int lo = hex_val(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[i] = (unsigned char)((hi << 4) | lo);
    }
    return true;
}


static bool is_valid_username(const char *u) {
    if (!u) return false;
    size_t len = strlen(u);
    if (len < 3 || len > 32) return false;
    if (isspace((unsigned char)u[0]) || isspace((unsigned char)u[len - 1])) {
        return false;
    }

    size_t start = 0;
    while (start < len && isspace((unsigned char)u[start])) start++;
    size_t end = len;
    while (end > start && isspace((unsigned char)u[end - 1])) end--;
    size_t trimmed_len = end - start;
    return trimmed_len >= 3 && trimmed_len <= 32;
}

static bool is_valid_password(const char *p) {
    if (!p) return false;
    size_t len = strlen(p);
    return len >= 1 && len <= 128;
}

static bool make_salted_hash(const char *password, char *out, size_t out_sz) {
    unsigned char salt[SALT_BYTES];
    unsigned char dk[HASH_BYTES];
    char salt_hex[SALT_BYTES * 2 + 1];
    char dk_hex[HASH_BYTES * 2 + 1];

    if (RAND_bytes(salt, SALT_BYTES) != 1) {
        return false;
    }

    int ok = PKCS5_PBKDF2_HMAC(
        password,
        (int)strlen(password),
        salt,
        SALT_BYTES,
        PBKDF2_ITERATIONS,
        EVP_sha256(),
        HASH_BYTES,
        dk
    );
    if (ok != 1) {
        OPENSSL_cleanse(salt, sizeof(salt));
        return false;
    }

    bytes_to_hex(salt, SALT_BYTES, salt_hex);
    bytes_to_hex(dk, HASH_BYTES, dk_hex);

    int written = snprintf(out, out_sz, "%s:%s", salt_hex, dk_hex);

    OPENSSL_cleanse(salt, sizeof(salt));
    OPENSSL_cleanse(dk, sizeof(dk));
    OPENSSL_cleanse(dk_hex, sizeof(dk_hex));

    return written > 0 && (size_t)written < out_sz;
}

static bool verify_salted_hash(const char *password, const char *stored) {
    if (!password || !stored) return false;

    const char *sep = strchr(stored, ':');
    if (!sep) return false;

    size_t salt_hex_len = (size_t)(sep - stored);
    if (salt_hex_len != SALT_BYTES * 2) return false;

    char salt_hex[SALT_BYTES * 2 + 1];
    memcpy(salt_hex, stored, salt_hex_len);
    salt_hex[salt_hex_len] = '\0';

    const char *expected_hash_hex = sep + 1;

    unsigned char salt[SALT_BYTES];
    unsigned char expected_dk[HASH_BYTES];
    unsigned char computed_dk[HASH_BYTES];

    if (!hex_to_bytes(salt_hex, SALT_BYTES, salt)) {
        OPENSSL_cleanse(salt_hex, sizeof(salt_hex));
        return false;
    }
    if (!hex_to_bytes(expected_hash_hex, HASH_BYTES, expected_dk)) {
        OPENSSL_cleanse(salt_hex, sizeof(salt_hex));
        OPENSSL_cleanse(salt, sizeof(salt));
        return false;
    }

    int ok = PKCS5_PBKDF2_HMAC(
        password,
        (int)strlen(password),
        salt,
        SALT_BYTES,
        PBKDF2_ITERATIONS,
        EVP_sha256(),
        HASH_BYTES,
        computed_dk
    );

    int diff = 1;
    if (ok == 1) {
        diff = CRYPTO_memcmp(expected_dk, computed_dk, HASH_BYTES);
    }

    OPENSSL_cleanse(salt_hex, sizeof(salt_hex));
    OPENSSL_cleanse(salt, sizeof(salt));
    OPENSSL_cleanse(expected_dk, sizeof(expected_dk));
    OPENSSL_cleanse(computed_dk, sizeof(computed_dk));

    return ok == 1 && diff == 0;
}

auth_status_t db_auth_login_or_register(
    sqlite3 *db,
    const char *username,
    const char *password,
    int *out_user_id
) {
    if (!db || !out_user_id) {
        return AUTH_ERR_DB;
    }
    if (!is_valid_username(username) || !is_valid_password(password)) {
        return AUTH_ERR_BAD_INPUT;
    }

    sqlite3_stmt *stmt = NULL;
    int rc;

    sqlite3_busy_timeout(db, 3000);
    sqlite3_exec(db, "PRAGMA foreign_keys = ON;", NULL, NULL, NULL);

    rc = sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL);
    if (rc != SQLITE_OK) {
        return AUTH_ERR_DB;
    }

    const char *sql_find =
        "SELECT id, password_hash FROM users WHERE username = ?1 COLLATE NOCASE;";

    rc = sqlite3_prepare_v2(db, sql_find, -1, &stmt, NULL);
    if (rc != SQLITE_OK) goto fail;

    sqlite3_bind_text(stmt, 1, username, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);

    if (rc == SQLITE_ROW) {
        int user_id = sqlite3_column_int(stmt, 0);
        const unsigned char *stored_hash = sqlite3_column_text(stmt, 1);

        bool valid = stored_hash && verify_salted_hash(password, (const char *)stored_hash);

        sqlite3_finalize(stmt);
        stmt = NULL;

        if (!valid) {
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            return AUTH_ERR_INVALID_CREDENTIALS;
        }

        const char *sql_touch =
            "UPDATE users SET last_login_at = CURRENT_TIMESTAMP WHERE id = ?1;";
        rc = sqlite3_prepare_v2(db, sql_touch, -1, &stmt, NULL);
        if (rc != SQLITE_OK) goto fail;

        sqlite3_bind_int(stmt, 1, user_id);
        if (sqlite3_step(stmt) != SQLITE_DONE) goto fail;

        sqlite3_finalize(stmt);
        stmt = NULL;

        if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
            return AUTH_ERR_DB;
        }

        *out_user_id = user_id;
        return AUTH_OK_LOGIN;
    }

    sqlite3_finalize(stmt);
    stmt = NULL;

    if (rc != SQLITE_DONE) goto fail;

    char stored_buf[STORED_HASH_MAX];
    if (!make_salted_hash(password, stored_buf, sizeof(stored_buf))) {
        goto fail;
    }

    const char *sql_ins_user =
        "INSERT INTO users (username, password_hash, last_login_at) "
        "VALUES (?1, ?2, CURRENT_TIMESTAMP);";
    rc = sqlite3_prepare_v2(db, sql_ins_user, -1, &stmt, NULL);
    if (rc != SQLITE_OK) goto cleanse_fail;

    sqlite3_bind_text(stmt, 1, username, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, stored_buf, -1, SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    stmt = NULL;

    OPENSSL_cleanse(stored_buf, sizeof(stored_buf));

    if (rc == SQLITE_CONSTRAINT) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        return AUTH_ERR_INVALID_CREDENTIALS;
    }
    if (rc != SQLITE_DONE) goto fail;

    int new_id = (int)sqlite3_last_insert_rowid(db);

    const char *sql_cfg = "INSERT INTO ship_configs (user_id) VALUES (?1);";
    rc = sqlite3_prepare_v2(db, sql_cfg, -1, &stmt, NULL);
    if (rc != SQLITE_OK) goto fail;
    sqlite3_bind_int(stmt, 1, new_id);
    if (sqlite3_step(stmt) != SQLITE_DONE) goto fail;
    sqlite3_finalize(stmt);
    stmt = NULL;

    const char *sql_stats = "INSERT INTO player_stats (user_id) VALUES (?1);";
    rc = sqlite3_prepare_v2(db, sql_stats, -1, &stmt, NULL);
    if (rc != SQLITE_OK) goto fail;
    sqlite3_bind_int(stmt, 1, new_id);
    if (sqlite3_step(stmt) != SQLITE_DONE) goto fail;
    sqlite3_finalize(stmt);
    stmt = NULL;

    if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
        return AUTH_ERR_DB;
    }

    *out_user_id = new_id;
    return AUTH_OK_CREATED;

cleanse_fail:
    OPENSSL_cleanse(stored_buf, sizeof(stored_buf));
fail:
    if (stmt) sqlite3_finalize(stmt);
    sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    return AUTH_ERR_DB;
}