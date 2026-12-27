#include "db_stats.h"

#include <stdio.h>

static int is_valid_ship_config(const ship_config_t *cfg) {
    if (!cfg) return 0;

    const int vals[8] = {
        cfg->propulsion,
        cfg->inertia_control,
        cfg->torpedo_speed,
        cfg->torpedo_range,
        cfg->fire_rate,
        cfg->torpedo_power,
        cfg->shield_power,
        cfg->shield_recharge
    };

    int sum = 0;
    for (int i = 0; i < 8; i++) {
        if (vals[i] < 1 || vals[i] > 5) return 0;
        sum += vals[i];
    }
    return sum == 24;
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

    if (!is_valid_ship_config(cfg)) {
        fprintf(stderr, "db_stats_save: caracteristiques invalides (doivent etre 1..5 et somme=24)\n");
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
int db_stats_load_counts(sqlite3 *db, int user_id, int *out_kills, int *out_deaths) {
    if (out_kills)  *out_kills = 0;
    if (out_deaths) *out_deaths = 0;
    if (!db || user_id <= 0) return -1;

    const char *sql =
        "SELECT COALESCE(kills, 0), COALESCE(deaths, 0)"
        " FROM player_stats WHERE user_id = ?1 LIMIT 1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        return -1;
    }
    sqlite3_bind_int(stmt, 1, user_id);
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        if (out_kills)  *out_kills  = sqlite3_column_int(stmt, 0);
        if (out_deaths) *out_deaths = sqlite3_column_int(stmt, 1);
    }
    sqlite3_finalize(stmt);
    return 0;
}

int db_stats_apply_combat_delta(sqlite3 *db, int user_id, int kills_delta, int deaths_delta) {
    if (!db || user_id <= 0) return -1;
    if (kills_delta == 0 && deaths_delta == 0) return 0;

    const char *sql =
        "INSERT INTO player_stats (user_id, kills, deaths, games_played, updated_at)"
        " VALUES (?1, ?2, ?3, 0, CURRENT_TIMESTAMP)"
        " ON CONFLICT(user_id) DO UPDATE SET"
        "   kills = kills + excluded.kills,"
        "   deaths = deaths + excluded.deaths,"
        "   updated_at = CURRENT_TIMESTAMP;";

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        fprintf(stderr, "db_stats_apply_combat_delta prepare: %s\n", sqlite3_errmsg(db));
        return -1;
    }
    sqlite3_bind_int(stmt, 1, user_id);
    sqlite3_bind_int(stmt, 2, kills_delta);
    sqlite3_bind_int(stmt, 3, deaths_delta);

    int rc = (sqlite3_step(stmt) == SQLITE_DONE) ? 0 : -1;
    if (rc != 0) {
        fprintf(stderr, "db_stats_apply_combat_delta step: %s\n", sqlite3_errmsg(db));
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