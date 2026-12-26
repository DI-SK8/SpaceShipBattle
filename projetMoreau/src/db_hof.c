#include "db_hof.h"

#include <stdio.h>
#include <string.h>



int db_hof_record_match(sqlite3 *db, int user_id, int won, int score) {
    (void)db;
    (void)user_id;
    (void)won;
    (void)score;
    /* A brancher proprement sur les tables de matchs/stats de la base. */
    return 0;
}

int db_hof_top(sqlite3 *db, int limit, hof_entry_t *out, int max_out, int *out_count) {
    if (!db || !out || !out_count || max_out <= 0) return -1;
    *out_count = 0;

    if (limit <= 0) limit = 10;
    if (limit > max_out) limit = max_out;

    const char *sql =
        "SELECT user_id, username,"
        "       COALESCE(wins, 0) AS wins,"
        "       COALESCE(losses, 0) AS losses,"
        "       COALESCE(kills, 0) AS best_score"
        " FROM v_hall_of_fame"
        " ORDER BY wins DESC, best_score DESC, losses ASC, username ASC"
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

        e->wins = sqlite3_column_int(stmt, 2);
        e->losses = sqlite3_column_int(stmt, 3);
        e->best_score = sqlite3_column_int(stmt, 4);
        count++;
    }

    sqlite3_finalize(stmt);
    *out_count = count;
    return 0;
}