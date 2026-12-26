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
    int skin_index; /* 0..15 cote client/JSON, converti en 1..16 (skin_id) en SQLite */
} ship_config_t;

int db_stats_ensure_table(sqlite3 *db);
int db_stats_save(sqlite3 *db, int user_id, const ship_config_t *cfg);
int db_stats_load(sqlite3 *db, int user_id, ship_config_t *out_cfg);

#endif