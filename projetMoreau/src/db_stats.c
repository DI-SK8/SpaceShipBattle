#include "db_stats.h"

#include <stdio.h>

int db_stats_ensure_table(sqlite3 *db) {
    const char *sql =
        "CREATE TABLE IF NOT EXISTS ship_configs ("
        "  user_id INTEGER PRIMARY KEY,"
        "  skin_id INTEGER NOT NULL DEFAULT 1,"
        "  propulsion INTEGER NOT NULL DEFAULT 3,"
        "  inertia_control INTEGER NOT NULL DEFAULT 3,"
        "  torpedo_speed INTEGER NOT NULL DEFAULT 3,"
        "  torpedo_range INTEGER NOT NULL DEFAULT 3,"
        "  fire_rate INTEGER NOT NULL DEFAULT 3,"
        "  torpedo_power INTEGER NOT NULL DEFAULT 3,"
        "  shield_power INTEGER NOT NULL DEFAULT 3,"
        "  shield_recharge INTEGER NOT NULL DEFAULT 3,"
        "  updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,"
        "  FOREIGN KEY (user_id) REFERENCES users(id) ON DELETE CASCADE,"
        "  CHECK (skin_id BETWEEN 1 AND 16),"
        "  CHECK (propulsion BETWEEN 1 AND 5),"
        "  CHECK (inertia_control BETWEEN 1 AND 5),"
        "  CHECK (torpedo_speed BETWEEN 1 AND 5),"
        "  CHECK (torpedo_range BETWEEN 1 AND 5),"
        "  CHECK (fire_rate BETWEEN 1 AND 5),"
        "  CHECK (torpedo_power BETWEEN 1 AND 5),"
        "  CHECK (shield_power BETWEEN 1 AND 5),"
        "  CHECK (shield_recharge BETWEEN 1 AND 5),"
        "  CHECK ("
        "    propulsion + inertia_control + torpedo_speed + torpedo_range +"
        "    fire_rate + torpedo_power + shield_power + shield_recharge = 24"
        "  )"
        ");";

    char *err = NULL;
    if (sqlite3_exec(db, sql, NULL, NULL, &err) != SQLITE_OK) {
        fprintf(stderr, "SQLite ship_configs: %s\n", err ? err : "err");
        fflush(stderr);
        sqlite3_free(err);
        return -1;
    }
    return 0;
}

int db_stats_save(sqlite3 *db, int user_id, const ship_config_t *cfg) {
    if (!db || !cfg || user_id <= 0) {
        fprintf(stderr, "db_stats_save: arguments invalides (user_id=%d)\n", user_id);
        fflush(stderr);
        return -1;
    }

    int skin_id = cfg->skin_index + 1;
    if (skin_id < 1 || skin_id > 16) {
        fprintf(stderr, "db_stats_save: skin_index hors plage (%d)\n", cfg->skin_index);
        fflush(stderr);
        return -1;
    }

    const char *sql =
        "INSERT INTO ship_configs ("
        "  user_id, skin_id, propulsion, inertia_control, torpedo_speed,"
        "  torpedo_range, fire_rate, torpedo_power, shield_power, shield_recharge"
        ") VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10)"
        "ON CONFLICT(user_id) DO UPDATE SET"
        "  skin_id = excluded.skin_id,"
        "  propulsion = excluded.propulsion,"
        "  inertia_control = excluded.inertia_control,"
        "  torpedo_speed = excluded.torpedo_speed,"
        "  torpedo_range = excluded.torpedo_range,"
        "  fire_rate = excluded.fire_rate,"
        "  torpedo_power = excluded.torpedo_power,"
        "  shield_power = excluded.shield_power,"
        "  shield_recharge = excluded.shield_recharge,"
        "  updated_at = CURRENT_TIMESTAMP;";

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        fprintf(stderr, "db_stats_save prepare: %s\n", sqlite3_errmsg(db));
        fflush(stderr);
        return -1;
    }

    sqlite3_bind_int(stmt, 1, user_id);
    sqlite3_bind_int(stmt, 2, skin_id);
    sqlite3_bind_int(stmt, 3, cfg->propulsion);
    sqlite3_bind_int(stmt, 4, cfg->inertia_control);
    sqlite3_bind_int(stmt, 5, cfg->torpedo_speed);
    sqlite3_bind_int(stmt, 6, cfg->torpedo_range);
    sqlite3_bind_int(stmt, 7, cfg->fire_rate);
    sqlite3_bind_int(stmt, 8, cfg->torpedo_power);
    sqlite3_bind_int(stmt, 9, cfg->shield_power);
    sqlite3_bind_int(stmt, 10, cfg->shield_recharge);

    int rc = 0;
    int step_rc = sqlite3_step(stmt);
    if (step_rc != SQLITE_DONE) {
        fprintf(stderr, "db_stats_save step (%d): %s\n", step_rc, sqlite3_errmsg(db));
        fflush(stderr);
        rc = -1;
    }
    sqlite3_finalize(stmt);
    return rc;
}

int db_stats_load(sqlite3 *db, int user_id, ship_config_t *out_cfg) {
    if (!db || !out_cfg || user_id <= 0) {
        fprintf(stderr, "db_stats_load: arguments invalides (user_id=%d)\n", user_id);
        fflush(stderr);
        return -1;
    }

    const char *sql =
        "SELECT skin_id, propulsion, inertia_control, torpedo_speed, torpedo_range,"
        "       fire_rate, torpedo_power, shield_power, shield_recharge"
        " FROM ship_configs WHERE user_id = ?1;";

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        fprintf(stderr, "db_stats_load prepare: %s\n", sqlite3_errmsg(db));
        fflush(stderr);
        return -1;
    }

    sqlite3_bind_int(stmt, 1, user_id);

    int rc = -1;
    int step_rc = sqlite3_step(stmt);
    if (step_rc == SQLITE_ROW) {
        int skin_id = sqlite3_column_int(stmt, 0);
        out_cfg->skin_index      = (skin_id >= 1 && skin_id <= 16) ? (skin_id - 1) : 0;
        out_cfg->propulsion      = sqlite3_column_int(stmt, 1);
        out_cfg->inertia_control = sqlite3_column_int(stmt, 2);
        out_cfg->torpedo_speed   = sqlite3_column_int(stmt, 3);
        out_cfg->torpedo_range   = sqlite3_column_int(stmt, 4);
        out_cfg->fire_rate       = sqlite3_column_int(stmt, 5);
        out_cfg->torpedo_power   = sqlite3_column_int(stmt, 6);
        out_cfg->shield_power    = sqlite3_column_int(stmt, 7);
        out_cfg->shield_recharge = sqlite3_column_int(stmt, 8);
        fprintf(stderr, "db_stats_load ok: user_id=%d skin_id=%d\n", user_id, skin_id);
        fflush(stderr);
        rc = 0;
    } else if (step_rc == SQLITE_DONE) {
        fprintf(stderr, "db_stats_load: aucune ligne pour user_id=%d\n", user_id);
        fflush(stderr);
    } else {
        fprintf(stderr, "db_stats_load step (%d): %s\n", step_rc, sqlite3_errmsg(db));
        fflush(stderr);
    }

    sqlite3_finalize(stmt);
    return rc;
}