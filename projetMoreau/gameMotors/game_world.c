#include "game_world.h"

#include <math.h>
#include <string.h>

#define SHIP_RADIUS    22.0f
#define TORP_RADIUS     5.0f
#define BASE_MAX_SPEED 460.0f
#define PI_F           3.14159265358979323846f

static int clamp_stat(int v) {
    if (v < 1) return 1;
    if (v > 5) return 5;
    return v;
}

static float wrap_angle_diff(float target, float current) {
    float diff = fmodf(target - current + PI_F, 2.0f * PI_F);
    if (diff < 0.0f) diff += 2.0f * PI_F;
    return diff - PI_F;
}

static float stat_accel(int propulsion) {
    static const float table[6] = { 0.0f, 220.0f, 290.0f, 360.0f, 440.0f, 530.0f };
    return table[clamp_stat(propulsion)];
}

static float stat_damping_factor(int inertia_control, float dt) {
    static const float table[6] = { 0.0f, 0.992f, 0.982f, 0.968f, 0.950f, 0.928f };
    float per_tick = table[clamp_stat(inertia_control)];
    return powf(per_tick, dt * 60.0f);
}

static float stat_turn_rate(int inertia_control) {
    static const float table[6] = { 0.0f, 3.2f, 4.1f, 5.2f, 6.5f, 8.0f };
    return table[clamp_stat(inertia_control)];
}

static float stat_torpedo_speed(int torpedo_speed) {
    static const float table[6] = { 0.0f, 420.0f, 520.0f, 640.0f, 770.0f, 910.0f };
    return table[clamp_stat(torpedo_speed)];
}

static float stat_torpedo_range(int torpedo_range) {
    static const float table[6] = { 0.0f, 320.0f, 430.0f, 560.0f, 710.0f, 880.0f };
    return table[clamp_stat(torpedo_range)];
}

static float stat_fire_interval(int fire_rate) {
    static const float table[6] = { 0.0f, 0.55f, 0.43f, 0.33f, 0.24f, 0.17f };
    return table[clamp_stat(fire_rate)];
}

static float stat_torpedo_damage(int torpedo_power) {
    static const float table[6] = { 0.0f, 12.0f, 18.0f, 25.0f, 34.0f, 45.0f };
    return table[clamp_stat(torpedo_power)];
}

static float stat_max_shield(int shield_power) {
    static const float table[6] = { 0.0f, 60.0f, 80.0f, 100.0f, 125.0f, 155.0f };
    return table[clamp_stat(shield_power)];
}

static float stat_shield_regen(int shield_recharge) {
    static const float table[6] = { 0.0f, 2.0f, 4.0f, 7.0f, 11.0f, 16.0f };
    return table[clamp_stat(shield_recharge)];
}

static uint8_t normalize_skin_id(int skin_index) {
    if (skin_index >= 1 && skin_index <= 16) return (uint8_t)skin_index;
    if (skin_index >= 0 && skin_index < 16)  return (uint8_t)(skin_index + 1);
    return 1u;
}

static void push_died_event(game_world_t *world, const game_world_ship_t *victim, int32_t killer_id) {
    if (world->died_count >= GAME_WORLD_MAX_EVENTS) return;
    game_player_died_t *ev = &world->died_events[world->died_count++];
    ev->victim_id = victim->user_id;
    ev->killer_id = killer_id;
    /* Compatibilite protocole : wins/losses ne sont plus utilises */
    ev->wins      = 0;
    ev->losses    = 0;
}

static game_world_ship_t *find_ship_by_id(game_world_t *world, int32_t user_id) {
    for (uint32_t i = 0; i < GAME_WORLD_MAX_SHIPS; i++) {
        if (world->ships[i].active && world->ships[i].user_id == user_id) {
            return &world->ships[i];
        }
    }
    return NULL;
}

static int count_active_ships(const game_world_t *world) {
    int n = 0;
    for (uint32_t i = 0; i < GAME_WORLD_MAX_SHIPS; i++) {
        if (world->ships[i].active) n++;
    }
    return n;
}

void game_world_init(game_world_t *world) {
    if (!world) return;
    memset(world, 0, sizeof(*world));
    world->next_torpedo_id = 1u;
}

int game_world_add_or_respawn_ship(
    game_world_t *world,
    int32_t user_id,
    const ship_config_t *cfg,
    int32_t kills,
    int32_t deaths,
    int32_t wins,
    int32_t losses
) {
    (void)wins;
    (void)losses;
    if (!world || !cfg) return -1;

    game_world_ship_t *slot = find_ship_by_id(world, user_id);
    if (!slot) {
        for (uint32_t i = 0; i < GAME_WORLD_MAX_SHIPS; i++) {
            if (!world->ships[i].active) {
                slot = &world->ships[i];
                break;
            }
        }
    }
    if (!slot) return -1;

    uint32_t seed = (uint32_t)user_id * 2654435761u + world->tick * 97u;
    float span_x = (GAME_WORLD_WIDTH > 400.0f) ? (GAME_WORLD_WIDTH - 400.0f) : 1.0f;
    float span_y = (GAME_WORLD_HEIGHT > 320.0f) ? (GAME_WORLD_HEIGHT - 320.0f) : 1.0f;
    float spawn_x = 200.0f + (float)(seed % (uint32_t)span_x);
    float spawn_y = 160.0f + (float)((seed >> 8) % (uint32_t)span_y);

    memset(slot, 0, sizeof(*slot));
    slot->active     = 1;
    slot->user_id    = user_id;
    slot->cfg        = *cfg;
    slot->skin_id    = normalize_skin_id(cfg->skin_index);
    slot->x          = spawn_x;
    slot->y          = spawn_y;
    slot->max_shield = stat_max_shield(cfg->shield_power);
    slot->shield     = slot->max_shield;
    slot->kills      = kills;
    slot->deaths     = deaths;
    slot->aim_dx     = 1.0f;
    slot->aim_dy     = 0.0f;
    return 0;
}

void game_world_remove_ship(game_world_t *world, int32_t user_id, int count_as_death) {
    if (!world) return;
    game_world_ship_t *ship = find_ship_by_id(world, user_id);
    if (!ship) return;

    if (count_as_death && count_active_ships(world) > 1) {
        ship->deaths += 1;
        push_died_event(world, ship, -1);
    }

    for (uint32_t i = 0; i < GAME_WORLD_MAX_TORPS; i++) {
        if (world->torpedoes[i].active && world->torpedoes[i].owner_id == user_id) {
            world->torpedoes[i].active = 0;
        }
    }

    ship->active = 0;
}

int game_world_apply_input(game_world_t *world, int32_t user_id, const game_input_state_t *input) {
    if (!world || !input) return -1;
    game_world_ship_t *ship = find_ship_by_id(world, user_id);
    if (!ship || !ship->active) return -1;

    ship->last_seq = input->seq;
    ship->thrust   = input->thrust ? 1u : 0u;
    ship->fire     = input->fire ? 1u : 0u;

    float len = sqrtf(input->aim_dx * input->aim_dx + input->aim_dy * input->aim_dy);
    if (len > 1e-4f && isfinite(len)) {
        ship->aim_dx = input->aim_dx / len;
        ship->aim_dy = input->aim_dy / len;
    }
    return 0;
}

static void spawn_torpedo(game_world_t *world, game_world_ship_t *ship) {
    for (uint32_t i = 0; i < GAME_WORLD_MAX_TORPS; i++) {
        game_world_torpedo_t *t = &world->torpedoes[i];
        if (t->active) continue;

        float dir_x = ship->aim_dx;
        float dir_y = ship->aim_dy;
        float len = sqrtf(dir_x * dir_x + dir_y * dir_y);
        if (len <= 1e-4f || !isfinite(len)) {
            dir_x = cosf(ship->angle);
            dir_y = sinf(ship->angle);
        } else {
            dir_x /= len;
            dir_y /= len;
        }

        float speed = stat_torpedo_speed(ship->cfg.torpedo_speed);
        float angle = atan2f(dir_y, dir_x);

        t->active         = 1;
        t->id             = world->next_torpedo_id++;
        if (world->next_torpedo_id == 0u) world->next_torpedo_id = 1u;
        t->owner_id       = ship->user_id;
        t->x              = ship->x + dir_x * (SHIP_RADIUS + 8.0f);
        t->y              = ship->y + dir_y * (SHIP_RADIUS + 8.0f);
        t->vx             = dir_x * speed;
        t->vy             = dir_y * speed;
        t->angle          = angle;
        t->damage         = stat_torpedo_damage(ship->cfg.torpedo_power);
        t->remaining_dist = stat_torpedo_range(ship->cfg.torpedo_range);
        return;
    }
}

void game_world_step(game_world_t *world, float dt) {
    if (!world || dt <= 0.0f || !isfinite(dt)) return;

    world->tick += 1u;

    /* 1. Vaisseaux : propulsion, inertie, rotation progressive, bouclier, tir */
    for (uint32_t i = 0; i < GAME_WORLD_MAX_SHIPS; i++) {
        game_world_ship_t *s = &world->ships[i];
        if (!s->active) continue;

        if (s->fire_cooldown > 0.0f) {
            s->fire_cooldown -= dt;
            if (s->fire_cooldown < 0.0f) s->fire_cooldown = 0.0f;
        }

        if (s->thrust) {
            float accel = stat_accel(s->cfg.propulsion);
            s->vx += s->aim_dx * accel * dt;
            s->vy += s->aim_dy * accel * dt;
        }

        float damp = stat_damping_factor(s->cfg.inertia_control, dt);
        s->vx *= damp;
        s->vy *= damp;

        float speed = sqrtf(s->vx * s->vx + s->vy * s->vy);
        if (speed > BASE_MAX_SPEED) {
            s->vx = (s->vx / speed) * BASE_MAX_SPEED;
            s->vy = (s->vy / speed) * BASE_MAX_SPEED;
            speed = BASE_MAX_SPEED;
        }

        s->x += s->vx * dt;
        s->y += s->vy * dt;

        /* Wrap toroidal horizontal et vertical */
        if (s->x < 0.0f) {
            s->x += GAME_WORLD_WIDTH;
        } else if (s->x >= GAME_WORLD_WIDTH) {
            s->x -= GAME_WORLD_WIDTH;
        }
        if (s->y < 0.0f) {
            s->y += GAME_WORLD_HEIGHT;
        } else if (s->y >= GAME_WORLD_HEIGHT) {
            s->y -= GAME_WORLD_HEIGHT;
        }

        /* Rotation progressive avec hysteresis autour de la zone morte de vitesse */
        float aim_angle = atan2f(s->aim_dy, s->aim_dx);
        float vel_angle = atan2f(s->vy, s->vx);
        float blend = 0.0f;
        if (speed >= 28.0f) {
            blend = 0.75f;
        } else if (speed > 10.0f) {
            blend = (speed - 10.0f) / 18.0f * 0.75f;
        }
        float target_angle = aim_angle + wrap_angle_diff(vel_angle, aim_angle) * blend;
        float max_step = stat_turn_rate(s->cfg.inertia_control) * dt;
        float diff = wrap_angle_diff(target_angle, s->angle);
        if (diff > max_step) diff = max_step;
        else if (diff < -max_step) diff = -max_step;
        s->angle = atan2f(sinf(s->angle + diff), cosf(s->angle + diff));

        s->shield += stat_shield_regen(s->cfg.shield_recharge) * dt;
        if (s->shield > s->max_shield) s->shield = s->max_shield;

        if (s->fire && s->fire_cooldown <= 0.0f) {
            spawn_torpedo(world, s);
            s->fire_cooldown = stat_fire_interval(s->cfg.fire_rate);
        }
    }

    /* 2. Torpilles : deplacement sans inertie + collisions */
    float hit_dist = SHIP_RADIUS + TORP_RADIUS;
    float hit_dist_sq = hit_dist * hit_dist;

    for (uint32_t i = 0; i < GAME_WORLD_MAX_TORPS; i++) {
        game_world_torpedo_t *t = &world->torpedoes[i];
        if (!t->active) continue;

        float step_x = t->vx * dt;
        float step_y = t->vy * dt;
        float step_dist = sqrtf(step_x * step_x + step_y * step_y);

        t->x += step_x;
        t->y += step_y;
        t->remaining_dist -= step_dist;

        if (t->remaining_dist <= 0.0f ||
            t->x < 0.0f || t->x > GAME_WORLD_WIDTH ||
            t->y < 0.0f || t->y > GAME_WORLD_HEIGHT) {
            t->active = 0;
            continue;
        }

        for (uint32_t j = 0; j < GAME_WORLD_MAX_SHIPS; j++) {
            game_world_ship_t *target = &world->ships[j];
            if (!target->active || target->user_id == t->owner_id) continue;

            float dx = target->x - t->x;
            float dy = target->y - t->y;
            if (dx * dx + dy * dy <= hit_dist_sq) {
                t->active = 0;
                target->shield -= t->damage;

                if (target->shield <= 0.0f) {
                    target->shield = 0.0f;
                    target->deaths += 1;

                    game_world_ship_t *killer = find_ship_by_id(world, t->owner_id);
                    if (killer) {
                        killer->kills += 1;
                    }

                    push_died_event(world, target, t->owner_id);
                    target->active = 0;
                }
                break;
            }
        }
    }
}

void game_world_build_snapshot(
    const game_world_t *world,
    game_snapshot_hdr_t *out_hdr,
    game_ship_state_t *out_ships,
    game_torpedo_state_t *out_torps
) {
    if (!world || !out_hdr) return;

    uint16_t s_count = 0;
    for (uint32_t i = 0; i < GAME_WORLD_MAX_SHIPS && s_count < GAME_PROTO_MAX_SHIPS; i++) {
        const game_world_ship_t *s = &world->ships[i];
        if (!s->active) continue;
        game_ship_state_t *dst = &out_ships[s_count++];
        memset(dst, 0, sizeof(*dst));
        dst->user_id    = s->user_id;
        dst->skin_id    = s->skin_id;
        dst->alive      = 1;
        dst->x          = s->x;
        dst->y          = s->y;
        dst->vx         = s->vx;
        dst->vy         = s->vy;
        dst->angle      = s->angle;
        dst->shield     = s->shield;
        dst->max_shield = s->max_shield;
        dst->kills      = s->kills;
        dst->deaths     = s->deaths;
    }

    uint16_t t_count = 0;
    for (uint32_t i = 0; i < GAME_WORLD_MAX_TORPS && t_count < GAME_PROTO_MAX_TORPS; i++) {
        const game_world_torpedo_t *t = &world->torpedoes[i];
        if (!t->active) continue;
        game_torpedo_state_t *dst = &out_torps[t_count++];
        dst->id       = t->id;
        dst->owner_id = t->owner_id;
        dst->x        = t->x;
        dst->y        = t->y;
        dst->angle    = t->angle;
    }

    out_hdr->tick          = world->tick;
    out_hdr->ship_count    = s_count;
    out_hdr->torpedo_count = t_count;
}

void game_world_clear_events(game_world_t *world) {
    if (!world) return;
    world->died_count = 0;
}