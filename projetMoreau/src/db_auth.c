#include "db_auth.h"

#include <ctype.h>
#include <openssl/crypto.h> /* CRYPTO_memcmp, OPENSSL_cleanse */
#include <openssl/evp.h>    /* PKCS5_PBKDF2_HMAC, EVP_sha256 */
#include <openssl/rand.h>   /* RAND_bytes (generateur aleatoire cryptographique) */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

/* === Parametres de securite pour le hachage === */
#define SALT_BYTES 16          /* Taille du sel aleatoire en octets (32 caracteres en hex) */
#define HASH_BYTES 32          /* Taille du hash final en octets (64 caracteres en hex) */
#define PBKDF2_ITERATIONS 100000 /* Nombre d'iterations (ralentit les attaques par force brute) */
#define STORED_HASH_MAX 256    /* Taille du buffer pour la chaine finale "SEL:mdpHash" */

/*
 * Convertit un tableau d'octets binaires en chaine hexadecimale lisible.
 * Exemple : {0x0A, 0xFF} -> "0aff"
 * Necessaire car SQLite stocke du TEXT dans password_hash.
 */
static void bytes_to_hex(const unsigned char *in, size_t len, char *out) {
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < len; ++i) {
        /* Quartets haut (4 bits de gauche) et bas (4 bits de droite) */
        out[i * 2]     = hex[(in[i] >> 4) & 0x0F];
        out[i * 2 + 1] = hex[in[i] & 0x0F];
    }
    out[len * 2] = '\0'; /* Termine toujours une chaine C par le caractere nul */
}

/*
 * Operation inverse : convertit une chaine hexadecimale en octets binaires.
 * Retourne false si la longueur ne correspond pas ou si un caractere n'est pas de l'hex.
 */
static bool hex_to_bytes(const char *hex, size_t expected_len, unsigned char *out) {
    if (strlen(hex) != expected_len * 2) {
        return false;
    }
    for (size_t i = 0; i < expected_len; ++i) {
        unsigned int byte = 0;
        /* Lit exactement 2 caracteres hexadecimaux (%2x) */
        if (sscanf(hex + (i * 2), "%2x", &byte) != 1) {
            return false;
        }
        out[i] = (unsigned char)byte;
    }
    return true;
}

/*
 * Valide le pseudo avant toute requete SQL.
 * Doit respecter la contrainte SQL : length(trim(username)) BETWEEN 3 AND 32.
 */
static bool is_valid_username(const char *u) {
    if (!u) return false;
    size_t len = strlen(u);
    if (len < 3 || len > 32) return false;
    /* Refuse les espaces au debut ou a la fin */
    if (isspace((unsigned char)u[0]) || isspace((unsigned char)u[len - 1])) {
        return false;
    }
    return true;
}

/*
 * Valide le mot de passe (non vide et taille raisonnable pour eviter les abus).
 */
static bool is_valid_password(const char *p) {
    if (!p) return false;
    size_t len = strlen(p);
    return len >= 1 && len <= 128;
}

/*
 * Cree un sel aleatoire et calcule le hash du mot de passe avec PBKDF2-HMAC-SHA256.
 * Ecrit le resultat dans `out` au format exact : "SEL:mdpHash" (les deux en hexadecimal).
 */
static bool make_salted_hash(const char *password, char *out, size_t out_sz) {
    unsigned char salt[SALT_BYTES];
    unsigned char dk[HASH_BYTES]; /* dk = Derived Key (le hash binaire genere) */
    char salt_hex[SALT_BYTES * 2 + 1];
    char dk_hex[HASH_BYTES * 2 + 1];

    /* 1. Genere un sel cryptographiquement aleatoire (unique par utilisateur) */
    if (RAND_bytes(salt, SALT_BYTES) != 1) {
        return false;
    }

    /* 2. Derive le mot de passe avec le sel et 100 000 iterations de HMAC-SHA256 */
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
        return false;
    }

    /* 3. Convertit sel et hash binaire en chaines hexadecimales */
    bytes_to_hex(salt, SALT_BYTES, salt_hex);
    bytes_to_hex(dk, HASH_BYTES, dk_hex);

    /* 4. Assemble sous la forme "SEL:mdpHash" */
    int written = snprintf(out, out_sz, "%s:%s", salt_hex, dk_hex);

    /* Efface le hash binaire de la RAM par hygiene de securite */
    OPENSSL_cleanse(dk, sizeof(dk));

    /* Verifie que la chaine n'a pas ete tronquee */
    return written > 0 && (size_t)written < out_sz;
}

/*
 * Verifie si un mot de passe en clair correspond a la chaine "SEL:mdpHash" stockee en base.
 */
static bool verify_salted_hash(const char *password, const char *stored) {
    if (!password || !stored) return false;

    /* 1. Cherche le separateur ':' entre le sel et le hash */
    const char *sep = strchr(stored, ':');
    if (!sep) return false;

    /* 2. Verifie que la partie sel a bien la longueur attendue (32 hex) */
    size_t salt_hex_len = (size_t)(sep - stored);
    if (salt_hex_len != SALT_BYTES * 2) return false;

    /* Copie la partie sel dans un buffer temporaire termine par '\0' */
    char salt_hex[SALT_BYTES * 2 + 1];
    memcpy(salt_hex, stored, salt_hex_len);
    salt_hex[salt_hex_len] = '\0';

    /* La partie hash commence juste apres ':' */
    const char *expected_hash_hex = sep + 1;

    unsigned char salt[SALT_BYTES];
    unsigned char expected_dk[HASH_BYTES];
    unsigned char computed_dk[HASH_BYTES];

    /* 3. Reconvertit le sel et le hash stockes de l'hex vers le binaire */
    if (!hex_to_bytes(salt_hex, SALT_BYTES, salt)) return false;
    if (!hex_to_bytes(expected_hash_hex, HASH_BYTES, expected_dk)) return false;

    /* 4. Recalcule le hash avec le mot de passe fourni et le MEME sel */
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
    if (ok != 1) {
        OPENSSL_cleanse(expected_dk, sizeof(expected_dk));
        return false;
    }

    /*
     * 5. Comparaison a temps constant (evite les timing attacks).
     * Retourne 0 si les deux tableaux d'octets sont strictement identiques.
     */
    int diff = CRYPTO_memcmp(expected_dk, computed_dk, HASH_BYTES);

    /* Nettoyage des buffers sensibles en memoire */
    OPENSSL_cleanse(expected_dk, sizeof(expected_dk));
    OPENSSL_cleanse(computed_dk, sizeof(computed_dk));

    return diff == 0;
}

/*
 * Fonction principale exposee dans db_auth.h.
 * Gere en une seule transaction atomique la connexion ou la creation du compte.
 */
auth_status_t db_auth_login_or_register(
    sqlite3 *db,
    const char *username,
    const char *password,
    int *out_user_id
) {
    /* Verification des pointeurs */
    if (!db || !out_user_id) {
        return AUTH_ERR_DB;
    }
    /* Validation des formats avant d'interroger la base */
    if (!is_valid_username(username) || !is_valid_password(password)) {
        return AUTH_ERR_BAD_INPUT;
    }

    sqlite3_stmt *stmt = NULL;
    int rc;

    /* Si la base est brievement verrouillee par un autre acces, attend jusqu'a 3s */
    sqlite3_busy_timeout(db, 3000);
    /* Garantit l'activation des cles etrangeres (ON DELETE CASCADE, etc.) */
    sqlite3_exec(db, "PRAGMA foreign_keys = ON;", NULL, NULL, NULL);

    /*
     * Demarre une transaction IMMEDIATE :
     * pose tout de suite un verrou d'ecriture pour eviter que deux clients
     * creent le meme username exactement au meme instant (race condition).
     */
    rc = sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL);
    if (rc != SQLITE_OK) {
        return AUTH_ERR_DB;
    }

    /* =====================================================================
     * ETAPE 1 : Chercher si le compte existe deja (insensible a la casse)
     * ===================================================================== */
    const char *sql_find =
        "SELECT id, password_hash FROM users WHERE username = ?1 COLLATE NOCASE;";

    /* Requete preparee : empeche toute injection SQL */
    rc = sqlite3_prepare_v2(db, sql_find, -1, &stmt, NULL);
    if (rc != SQLITE_OK) goto fail;

    /* Remplace ?1 par username */
    sqlite3_bind_text(stmt, 1, username, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);

    /* --- CAS A : le joueur existe deja -> verification du mot de passe --- */
    if (rc == SQLITE_ROW) {
        int user_id = sqlite3_column_int(stmt, 0);
        const unsigned char *stored_hash = sqlite3_column_text(stmt, 1);

        bool valid = stored_hash && verify_salted_hash(password, (const char *)stored_hash);

        /* Toujours liberer le statement apres lecture */
        sqlite3_finalize(stmt);
        stmt = NULL;

        if (!valid) {
            /* Mauvais mot de passe : on annule la transaction et on refuse */
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            return AUTH_ERR_INVALID_CREDENTIALS;
        }

        /* Mot de passe valide : on met a jour la date de derniere connexion */
        const char *sql_touch =
            "UPDATE users SET last_login_at = CURRENT_TIMESTAMP WHERE id = ?1;";
        rc = sqlite3_prepare_v2(db, sql_touch, -1, &stmt, NULL);
        if (rc != SQLITE_OK) goto fail;

        sqlite3_bind_int(stmt, 1, user_id);
        if (sqlite3_step(stmt) != SQLITE_DONE) goto fail;

        sqlite3_finalize(stmt);
        stmt = NULL;

        /* Valide la transaction */
        if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
            return AUTH_ERR_DB;
        }

        *out_user_id = user_id;
        return AUTH_OK_LOGIN;
    }

    /* Libere le statement de recherche si aucune ligne n'a ete trouvee */
    sqlite3_finalize(stmt);
    stmt = NULL;

    /* Si sqlite3_step n'a pas renvoye SQLITE_DONE, c'est une vraie erreur SQL */
    if (rc != SQLITE_DONE) goto fail;

    /* =====================================================================
     * ETAPE 2 : CAS B : le compte n'existe pas -> creation automatique
     * ===================================================================== */
    char stored_buf[STORED_HASH_MAX];
    if (!make_salted_hash(password, stored_buf, sizeof(stored_buf))) {
        goto fail;
    }

    /* 2.1 Insertion dans la table users */
    const char *sql_ins_user =
        "INSERT INTO users (username, password_hash, last_login_at) "
        "VALUES (?1, ?2, CURRENT_TIMESTAMP);";
    rc = sqlite3_prepare_v2(db, sql_ins_user, -1, &stmt, NULL);
    if (rc != SQLITE_OK) goto cleanse_fail;

    sqlite3_bind_text(stmt, 1, username, -1, SQLITE_STATIC);
    /* SQLITE_TRANSIENT demande a SQLite de copier stored_buf immediatement */
    sqlite3_bind_text(stmt, 2, stored_buf, -1, SQLITE_TRANSIENT);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    stmt = NULL;

    /* On efface le buffer contenant SEL:mdpHash maintenant qu'il est copie */
    OPENSSL_cleanse(stored_buf, sizeof(stored_buf));

    /* Securite supplementaire si une contrainte UNIQUE a saute */
    if (rc == SQLITE_CONSTRAINT) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        return AUTH_ERR_INVALID_CREDENTIALS;
    }
    if (rc != SQLITE_DONE) goto fail;

    /* Recupere l'id auto-incremente qui vient d'etre cree dans users */
    int new_id = (int)sqlite3_last_insert_rowid(db);

    /* 2.2 Creation de la config vaisseau par defaut (8 x 3 = 24 points) */
    const char *sql_cfg = "INSERT INTO ship_configs (user_id) VALUES (?1);";
    rc = sqlite3_prepare_v2(db, sql_cfg, -1, &stmt, NULL);
    if (rc != SQLITE_OK) goto fail;
    sqlite3_bind_int(stmt, 1, new_id);
    if (sqlite3_step(stmt) != SQLITE_DONE) goto fail;
    sqlite3_finalize(stmt);
    stmt = NULL;

    /* 2.3 Creation des statistiques par defaut (tout a 0) */
    const char *sql_stats = "INSERT INTO player_stats (user_id) VALUES (?1);";
    rc = sqlite3_prepare_v2(db, sql_stats, -1, &stmt, NULL);
    if (rc != SQLITE_OK) goto fail;
    sqlite3_bind_int(stmt, 1, new_id);
    if (sqlite3_step(stmt) != SQLITE_DONE) goto fail;
    sqlite3_finalize(stmt);
    stmt = NULL;

    /* Tout a reussi : on valide les 3 insertions d'un seul coup */
    if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
        return AUTH_ERR_DB;
    }

    *out_user_id = new_id;
    return AUTH_OK_CREATED;

cleanse_fail:
    OPENSSL_cleanse(stored_buf, sizeof(stored_buf));
fail:
    /* Nettoyage propre en cas d'erreur : evite les fuites memoire et annule tout */
    if (stmt) sqlite3_finalize(stmt);
    sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    return AUTH_ERR_DB;
}