#include "db_init.h"

#include <stdio.h>

static int object_exists(sqlite3 *db, const char *kind, const char *name, int *exists_out) {
    const char *sql =
        "SELECT 1 FROM sqlite_master WHERE type = ?1 AND name = ?2 LIMIT 1;";

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        fprintf(stderr, "[DB_INIT] prepare erreur: %s\n", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_text(stmt, 1, kind, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, name, -1, SQLITE_STATIC);

    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        *exists_out = 1;
        sqlite3_finalize(stmt);
        return 0;
    }
    if (rc == SQLITE_DONE) {
        *exists_out = 0;
        sqlite3_finalize(stmt);
        return 0;
    }

    fprintf(stderr, "[DB_INIT] step erreur (%s %s): %s\n", kind, name, sqlite3_errmsg(db));
    sqlite3_finalize(stmt);
    return -1;
}

int db_init_verify_schema(sqlite3 *db, const char *schema_path_hint) {
    if (!db) return -1;

    static const struct {
        const char *kind;
        const char *name;
    } required[] = {
        { "table", "users" },
        { "table", "ship_configs" },
        { "table", "player_stats" },
        { "table", "matches" },
        { "table", "match_participants" },
        { "view",  "v_player_profile" },
        { "view",  "v_hall_of_fame" },
    };

    const size_t n = sizeof(required) / sizeof(required[0]);
    int missing = 0;

    for (size_t i = 0; i < n; i++) {
        int exists = 0;
        if (object_exists(db, required[i].kind, required[i].name, &exists) != 0) {
            return -1;
        }
        if (!exists) {
            fprintf(stderr, "[DB_INIT] Manquant: %s '%s'\n", required[i].kind, required[i].name);
            missing = 1;
        }
    }

    if (missing) {
        fprintf(stderr,
                "[DB_INIT] Base non conforme. Applique le schema avant de lancer le serveur%s%s\n",
                schema_path_hint ? " : " : "",
                schema_path_hint ? schema_path_hint : "");
        fflush(stderr);
        return -1;
    }

    printf("[DB_INIT] Schema verifie avec succes.\n");
    fflush(stdout);
    return 0;
}