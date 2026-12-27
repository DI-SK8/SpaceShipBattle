#ifndef DB_STATS_H
#define DB_STATS_H

#include <sqlite3.h>

typedef struct {
    int propulsion;
    int inertia_control;
    int torpedo_speed;
    int torpedo_range;
    int fire_rate;
    int torpedo_power;
    int shield_power;
    int shield_recharge;
    int skin_index;
} ship_config_t;

int db_stats_save(sqlite3 *db, int user_id, const ship_config_t *cfg);

int db_stats_load(sqlite3 *db, int user_id, ship_config_t *out_cfg);

int db_stats_load_counts(sqlite3 *db, int user_id, int *out_kills, int *out_deaths);

int db_stats_apply_combat_delta(sqlite3 *db, int user_id, int kills_delta, int deaths_delta);

#endif