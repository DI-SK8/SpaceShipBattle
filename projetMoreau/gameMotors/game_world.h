#ifndef GAME_WORLD_H
#define GAME_WORLD_H

#include "../config/config.h"
#include "../protocol/game_protocol.h"
#include <stdint.h>

#include "db_stats.h"

#define GAME_WORLD_WIDTH        1600.0f
#define GAME_WORLD_HEIGHT       1000.0f
#define GAME_WORLD_MAX_SHIPS    GAME_PROTO_MAX_SHIPS
#define GAME_WORLD_MAX_TORPS    GAME_PROTO_MAX_TORPS
#define GAME_WORLD_MAX_EVENTS   32u

typedef struct {
    int            active;
    int32_t        user_id;
    uint8_t        skin_id;
    ship_config_t  cfg;

    float          x;
    float          y;
    float          vx;
    float          vy;
    float          angle;

    float          shield;
    float          max_shield;
    float          fire_cooldown;

    int32_t        kills;
    int32_t        deaths;
    int32_t        wins;
    int32_t        losses;

    uint32_t       last_seq;
    uint8_t        thrust;
    uint8_t        fire;
    float          aim_dx;
    float          aim_dy;
} game_world_ship_t;

typedef struct {
    int      active;
    uint32_t id;
    int32_t  owner_id;
    float    x;
    float    y;
    float    vx;
    float    vy;
    float    angle;
    float    damage;
    float    remaining_dist;
} game_world_torpedo_t;

typedef struct {
    uint32_t           tick;
    uint32_t           next_torpedo_id;
    game_world_ship_t  ships[GAME_WORLD_MAX_SHIPS];
    game_world_torpedo_t torpedoes[GAME_WORLD_MAX_TORPS];

    game_player_died_t died_events[GAME_WORLD_MAX_EVENTS];
    uint32_t           died_count;
} game_world_t;

void game_world_init(game_world_t *world);

int game_world_add_or_respawn_ship(
    game_world_t *world,
    int32_t user_id,
    const ship_config_t *cfg,
    int32_t kills,
    int32_t deaths,
    int32_t wins,
    int32_t losses
);


void game_world_remove_ship(game_world_t *world, int32_t user_id, int count_as_death);

int game_world_apply_input(game_world_t *world, int32_t user_id, const game_input_state_t *input);

void game_world_step(game_world_t *world, float dt);

void game_world_build_snapshot(
    const game_world_t *world,
    game_snapshot_hdr_t *out_hdr,
    game_ship_state_t *out_ships,
    game_torpedo_state_t *out_torps
);

void game_world_clear_events(game_world_t *world);

#endif