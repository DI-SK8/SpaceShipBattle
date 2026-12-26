#ifndef GAME_PROTOCOL_H
#define GAME_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#define GAME_PROTO_MAGIC      0x53534231u /* SSB1 */
#define GAME_PROTO_MAX_SHIPS  16u
#define GAME_PROTO_MAX_TORPS  128u
#define GAME_PROTO_MAX_FRAME  65536u

typedef enum {
    GAME_MSG_INPUT_STATE = 1, /* client -> serveur */
    GAME_MSG_SNAPSHOT    = 2, /* serveur -> client */
    GAME_MSG_PLAYER_DIED = 3  /* serveur -> client */
} game_msg_type_t;

typedef struct {
    uint32_t magic;
    uint16_t type;
    uint16_t payload_len;
} game_pkt_hdr_t;

typedef struct {
    uint32_t seq;
    uint8_t  thrust;      /* 0 ou 1 */
    uint8_t  fire;        /* 0 ou 1 */
    uint16_t reserved;
    float    aim_dx;      /*vectr */
    float    aim_dy;
} game_input_state_t;

typedef struct {
    int32_t  user_id;
    uint8_t  skin_id;
    uint8_t  alive;
    uint16_t reserved;
    float    x;
    float    y;
    float    vx;
    float    vy;
    float    angle;       
    float    shield;
    float    max_shield;
    int32_t  kills;
    int32_t  deaths;
} game_ship_state_t;

typedef struct {
    uint32_t id;
    int32_t  owner_id;
    float    x;
    float    y;
    float    angle;
} game_torpedo_state_t;

typedef struct {
    uint32_t tick;
    uint16_t ship_count;
    uint16_t torpedo_count;
} game_snapshot_hdr_t;

typedef struct {
    int32_t victim_id;
    int32_t killer_id;  /* -1 si suicide / deconnexion */
} game_player_died_t;

int game_proto_write_header(uint8_t *dst, size_t cap, uint16_t type, uint16_t payload_len);
int game_proto_read_header(const uint8_t *src, size_t len, game_pkt_hdr_t *out);
int game_proto_decode_input(const uint8_t *src, size_t len, game_input_state_t *out);
int game_proto_encode_player_died(uint8_t *dst, size_t cap, const game_player_died_t *msg);
int game_proto_encode_snapshot(
    uint8_t *dst,
    size_t cap,
    const game_snapshot_hdr_t *hdr,
    const game_ship_state_t *ships,
    const game_torpedo_state_t *torps
);

#endif