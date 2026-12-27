#ifndef GAME_PROTOCOL_H
#define GAME_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#define GAME_PROTO_MAGIC        0x53534231u /* SSB1 */
#define GAME_PROTO_HDR_SIZE     8u
#define GAME_PROTO_MAX_SHIPS    16u
#define GAME_PROTO_MAX_TORPS    128u
#define GAME_PROTO_MAX_FRAME    65536u
#define GAME_PROTO_MAX_HOF      64u
#define GAME_PROTO_MAX_NAME_LEN 64u

typedef enum {
    GAME_MSG_INPUT_STATE  = 1,  /* client -> serveur */
    GAME_MSG_SNAPSHOT     = 2,  /* serveur -> client */
    GAME_MSG_PLAYER_DIED  = 3,  /* serveur -> client */
    GAME_MSG_SET_STATE    = 4,  /* client <-> serveur */
    GAME_MSG_QUIT         = 5,  /* client -> serveur */
    GAME_MSG_AUTH_REQ     = 10, /* client -> serveur */
    GAME_MSG_AUTH_RESP    = 11, /* serveur -> client */
    GAME_MSG_STATS_SUBMIT = 20, /* client -> serveur */
    GAME_MSG_STATS_RESP   = 21, /* serveur -> client */
    GAME_MSG_HOF_REQ      = 30, /* client -> serveur */
    GAME_MSG_HOF_RESP     = 31  /* serveur -> client */
} game_msg_type_t;

typedef enum {
    GAME_STATE_LOGIN = 0,
    GAME_STATE_LOBBY = 1,
    GAME_STATE_GAME  = 2
} game_wire_state_t;

typedef enum {
    GAME_AUTH_OK_LOGIN             = 0,
    GAME_AUTH_OK_CREATED           = 1,
    GAME_AUTH_ERR_INVALID_CREDS    = 2,
    GAME_AUTH_ERR_BAD_INPUT        = 3,
    GAME_AUTH_ERR_DB               = 4,
    GAME_AUTH_ERR_ALREADY_LOGGED_IN = 5
} game_auth_status_t;

typedef enum {
    GAME_STATS_OK          = 0,
    GAME_STATS_ERR_INVALID = 1,
    GAME_STATS_ERR_DB      = 2
} game_stats_status_t;

typedef enum {
    GAME_HOF_OK     = 0,
    GAME_HOF_ERR_DB = 1
} game_hof_status_t;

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
    float    aim_dx;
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

typedef struct {
    uint8_t state;
} game_set_state_t;

typedef struct {
    char username[65];
    char password[129];
} game_auth_req_t;

typedef struct {
    uint8_t status;
    int32_t user_id;
    int32_t kills;
    int32_t deaths;
    uint8_t skin_index;
    uint8_t stats[8]; /* propulsion, inertia, torp_spd, torp_rng, fire_rate, torp_pwr, shield_pwr, shield_rec */
} game_auth_resp_t;

typedef struct {
    int32_t user_id;
    uint8_t skin_index;
    uint8_t stats[8];
} game_stats_submit_t;

typedef struct {
    uint8_t status;
} game_stats_resp_t;

typedef struct {
    uint16_t limit;
} game_hof_req_t;

typedef struct {
    int32_t rank;
    int32_t user_id;
    int32_t kills;
    int32_t deaths;
    int32_t best_score;
    char    username[GAME_PROTO_MAX_NAME_LEN + 1];
} game_hof_entry_t;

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

int game_proto_encode_set_state(uint8_t *dst, size_t cap, uint8_t state);
int game_proto_decode_set_state(const uint8_t *src, size_t len, game_set_state_t *out);
int game_proto_encode_quit(uint8_t *dst, size_t cap);

int game_proto_decode_auth_req(const uint8_t *src, size_t len, game_auth_req_t *out);
int game_proto_encode_auth_resp(uint8_t *dst, size_t cap, const game_auth_resp_t *msg);

int game_proto_decode_stats_submit(const uint8_t *src, size_t len, game_stats_submit_t *out);
int game_proto_encode_stats_resp(uint8_t *dst, size_t cap, uint8_t status);

int game_proto_decode_hof_req(const uint8_t *src, size_t len, game_hof_req_t *out);
int game_proto_encode_hof_resp(
    uint8_t *dst,
    size_t cap,
    uint8_t status,
    const game_hof_entry_t *entries,
    uint16_t count
);

#endif