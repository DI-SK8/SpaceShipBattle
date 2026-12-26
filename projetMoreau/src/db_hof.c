#include "db_hof.h"

#include <stdio.h>
#include <string.h>

int db_hof_record_match(sqlite3 *db, int user_id, int won, int score) {
    if (!db || user_id <= 0) return -1;
    (void)won;
    (void)score;

    const char *sql =
        "INSERT INTO player_stats (user_id, kills, deaths, games_played, updated_at)"
        " VALUES (?1, 0, 0, 1, CURRENT_TIMESTAMP)"
        " ON CONFLICT(user_id) DO UPDATE SET"
        "   games_played = games_played + 1,"
        "   updated_at = CURRENT_TIMESTAMP;";

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        fprintf(stderr, "db_hof_record_match prepare: %s\n", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int(stmt, 1, user_id);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        fprintf(stderr, "db_hof_record_match step: %s\n", sqlite3_errmsg(db));
        return -1;
    }
    return 0;
}

int db_hof_top(sqlite3 *db, int limit, hof_entry_t *out, int max_out, int *out_count) {
    if (!db || !out || !out_count || max_out <= 0) return -1;
    *out_count = 0;

    if (limit <= 0) limit = 10;
    if (limit > max_out) limit = max_out;

    memset(out, 0, sizeof(*out) * (size_t)max_out);

    const char *sql =
        "SELECT user_id, username,"
        "       COALESCE(kills, 0) AS kills,"
        "       COALESCE(deaths, 0) AS deaths,"
        "       COALESCE(kd_ratio, 0.0) AS kd_ratio"
        " FROM v_hall_of_fame"
        " ORDER BY kills DESC, kd_ratio DESC, deaths ASC, username ASC"
        " LIMIT ?1;";

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        fprintf(stderr, "db_hof_top prepare: %s\n", sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int(stmt, 1, limit);

    int count = 0;
    while (count < limit && sqlite3_step(stmt) == SQLITE_ROW) {
        hof_entry_t *e = &out[count];
        e->rank = count + 1;
        e->user_id = sqlite3_column_int(stmt, 0);

        const unsigned char *txt = sqlite3_column_text(stmt, 1);
        snprintf(e->username, sizeof(e->username), "%s", txt ? (const char *)txt : "?");

        int kills = sqlite3_column_int(stmt, 2);
        int deaths = sqlite3_column_int(stmt, 3);
        double kd = sqlite3_column_double(stmt, 4);

        /* Si db_hof.h a ete mis a jour avec kills/deaths, remplace les 3 lignes suivantes */
        e->kills = kills;
        e->deaths = deaths;
        e->best_score = (int)(kd * 100.0);
        count++;
    }

    sqlite3_finalize(stmt);
    *out_count = count;
    return 0;
}