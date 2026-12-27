#include "game_protocol.h"

#include <limits.h>
#include <string.h>

static void write_u16_be(uint8_t *dst, uint16_t v) {
    dst[0] = (uint8_t)((v >> 8) & 0xFFu);
    dst[1] = (uint8_t)(v & 0xFFu);
}

static uint16_t read_u16_be(const uint8_t *src) {
    return (uint16_t)(((uint16_t)src[0] << 8) | (uint16_t)src[1]);
}

static void write_u32_be(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)((v >> 24) & 0xFFu);
    dst[1] = (uint8_t)((v >> 16) & 0xFFu);
    dst[2] = (uint8_t)((v >> 8) & 0xFFu);
    dst[3] = (uint8_t)(v & 0xFFu);
}

static uint32_t read_u32_be(const uint8_t *src) {
    return ((uint32_t)src[0] << 24) |
           ((uint32_t)src[1] << 16) |
           ((uint32_t)src[2] << 8)  |
           (uint32_t)src[3];
}

static void write_f32_be(uint8_t *dst, float f) {
    uint32_t bits = 0;
    memcpy(&bits, &f, sizeof(bits));
    write_u32_be(dst, bits);
}

static float read_f32_be(const uint8_t *src) {
    uint32_t bits = read_u32_be(src);
    float f = 0.0f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

int game_proto_write_header(uint8_t *dst, size_t cap, uint16_t type, uint16_t payload_len) {
    if (!dst || cap < GAME_PROTO_HDR_SIZE) return -1;
    write_u32_be(dst + 0, GAME_PROTO_MAGIC);
    write_u16_be(dst + 4, type);
    write_u16_be(dst + 6, payload_len);
    return (int)GAME_PROTO_HDR_SIZE;
}

int game_proto_read_header(const uint8_t *src, size_t len, game_pkt_hdr_t *out) {
    if (!src || !out || len < GAME_PROTO_HDR_SIZE) return -1;
    out->magic = read_u32_be(src + 0);
    out->type = read_u16_be(src + 4);
    out->payload_len = read_u16_be(src + 6);
    if (out->magic != GAME_PROTO_MAGIC) return -1;
    return 0;
}

int game_proto_decode_input(const uint8_t *src, size_t len, game_input_state_t *out) {
    if (!src || !out || len < 16u) return -1;
    out->seq = read_u32_be(src + 0);
    out->thrust = src[4];
    out->fire = src[5];
    out->reserved = read_u16_be(src + 6);
    out->aim_dx = read_f32_be(src + 8);
    out->aim_dy = read_f32_be(src + 12);
    return 0;
}

int game_proto_encode_player_died(uint8_t *dst, size_t cap, const game_player_died_t *msg) {
    if (!dst || !msg || cap < 16u) return -1;
    if (game_proto_write_header(dst, cap, GAME_MSG_PLAYER_DIED, 8u) < 0) return -1;
    write_u32_be(dst + 8,  (uint32_t)msg->victim_id);
    write_u32_be(dst + 12, (uint32_t)msg->killer_id);
    return 16;
}

int game_proto_encode_snapshot(
    uint8_t *dst,
    size_t cap,
    const game_snapshot_hdr_t *hdr,
    const game_ship_state_t *ships,
    const game_torpedo_state_t *torps
) {
    if (!dst || !hdr) return -1;
    if (hdr->ship_count > GAME_PROTO_MAX_SHIPS || hdr->torpedo_count > GAME_PROTO_MAX_TORPS) return -1;
    if (hdr->ship_count > 0 && !ships) return -1;
    if (hdr->torpedo_count > 0 && !torps) return -1;

    size_t ships_bytes = (size_t)hdr->ship_count * 44u;
    size_t torps_bytes = (size_t)hdr->torpedo_count * 20u;
    size_t payload_len = 8u + ships_bytes + torps_bytes;
    if (payload_len > GAME_PROTO_MAX_FRAME || payload_len > UINT16_MAX) return -1;

    size_t total_len = GAME_PROTO_HDR_SIZE + payload_len;
    if (cap < total_len || total_len > (size_t)INT_MAX) return -1;

    if (game_proto_write_header(dst, cap, GAME_MSG_SNAPSHOT, (uint16_t)payload_len) < 0) return -1;

    uint8_t *p = dst + GAME_PROTO_HDR_SIZE;
    write_u32_be(p + 0, hdr->tick);
    write_u16_be(p + 4, hdr->ship_count);
    write_u16_be(p + 6, hdr->torpedo_count);
    p += 8;

    for (uint16_t i = 0; i < hdr->ship_count; i++) {
        const game_ship_state_t *s = &ships[i];
        write_u32_be(p + 0,  (uint32_t)s->user_id);
        p[4] = s->skin_id;
        p[5] = s->alive;
        write_u16_be(p + 6,  s->reserved);
        write_f32_be(p + 8,  s->x);
        write_f32_be(p + 12, s->y);
        write_f32_be(p + 16, s->vx);
        write_f32_be(p + 20, s->vy);
        write_f32_be(p + 24, s->angle);
        write_f32_be(p + 28, s->shield);
        write_f32_be(p + 32, s->max_shield);
        write_u32_be(p + 36, (uint32_t)s->kills);
        write_u32_be(p + 40, (uint32_t)s->deaths);
        p += 44;
    }

    for (uint16_t i = 0; i < hdr->torpedo_count; i++) {
        const game_torpedo_state_t *t = &torps[i];
        write_u32_be(p + 0,  t->id);
        write_u32_be(p + 4,  (uint32_t)t->owner_id);
        write_f32_be(p + 8,  t->x);
        write_f32_be(p + 12, t->y);
        write_f32_be(p + 16, t->angle);
        p += 20;
    }

    return (int)total_len;
}

int game_proto_encode_set_state(uint8_t *dst, size_t cap, uint8_t state) {
    if (!dst || cap < GAME_PROTO_HDR_SIZE + 1u) return -1;
    if (game_proto_write_header(dst, cap, GAME_MSG_SET_STATE, 1u) < 0) return -1;
    dst[8] = state;
    return 9;
}

int game_proto_decode_set_state(const uint8_t *src, size_t len, game_set_state_t *out) {
    if (!src || !out || len < 1u) return -1;
    out->state = src[0];
    return 0;
}

int game_proto_encode_quit(uint8_t *dst, size_t cap) {
    return game_proto_write_header(dst, cap, GAME_MSG_QUIT, 0u);
}

int game_proto_decode_auth_req(const uint8_t *src, size_t len, game_auth_req_t *out) {
    if (!src || !out || len < 2u) return -1;
    uint8_t ulen = src[0];
    uint8_t plen = src[1];
    if (ulen == 0 || plen == 0) return -1;
    if ((size_t)ulen >= sizeof(out->username) || (size_t)plen >= sizeof(out->password)) return -1;
    if (len < 2u + (size_t)ulen + (size_t)plen) return -1;

    memcpy(out->username, src + 2u, ulen);
    out->username[ulen] = '\0';
    memcpy(out->password, src + 2u + ulen, plen);
    out->password[plen] = '\0';
    return 0;
}

int game_proto_encode_auth_resp(uint8_t *dst, size_t cap, const game_auth_resp_t *msg) {
    const size_t payload_len = 1u + 4u + 4u + 4u + 1u + 8u; /* 22 octets */
    if (!dst || !msg || cap < GAME_PROTO_HDR_SIZE + payload_len) return -1;
    if (game_proto_write_header(dst, cap, GAME_MSG_AUTH_RESP, (uint16_t)payload_len) < 0) return -1;

    uint8_t *p = dst + GAME_PROTO_HDR_SIZE;
    p[0] = msg->status;
    write_u32_be(p + 1, (uint32_t)msg->user_id);
    write_u32_be(p + 5, (uint32_t)msg->kills);
    write_u32_be(p + 9, (uint32_t)msg->deaths);
    p[13] = msg->skin_index;
    memcpy(p + 14, msg->stats, 8u);
    return (int)(GAME_PROTO_HDR_SIZE + payload_len);
}

int game_proto_decode_stats_submit(const uint8_t *src, size_t len, game_stats_submit_t *out) {
    if (!src || !out || len < 13u) return -1;
    out->user_id = (int32_t)read_u32_be(src + 0);
    out->skin_index = src[4];
    memcpy(out->stats, src + 5, 8u);
    return 0;
}

int game_proto_encode_stats_resp(uint8_t *dst, size_t cap, uint8_t status) {
    if (!dst || cap < GAME_PROTO_HDR_SIZE + 1u) return -1;
    if (game_proto_write_header(dst, cap, GAME_MSG_STATS_RESP, 1u) < 0) return -1;
    dst[8] = status;
    return 9;
}

int game_proto_decode_hof_req(const uint8_t *src, size_t len, game_hof_req_t *out) {
    if (!src || !out || len < 2u) return -1;
    out->limit = read_u16_be(src + 0);
    return 0;
}

int game_proto_encode_hof_resp(
    uint8_t *dst,
    size_t cap,
    uint8_t status,
    const game_hof_entry_t *entries,
    uint16_t count
) {
    if (!dst || (count > 0 && !entries)) return -1;
    if (count > GAME_PROTO_MAX_HOF) return -1;

    size_t payload_len = 3u;
    size_t name_lens[GAME_PROTO_MAX_HOF];
    for (uint16_t i = 0; i < count; i++) {
        size_t nlen = strnlen(entries[i].username, GAME_PROTO_MAX_NAME_LEN);
        name_lens[i] = nlen;
        payload_len += 20u + 1u + nlen;
    }
    if (payload_len > UINT16_MAX || cap < GAME_PROTO_HDR_SIZE + payload_len) return -1;

    if (game_proto_write_header(dst, cap, GAME_MSG_HOF_RESP, (uint16_t)payload_len) < 0) return -1;

    uint8_t *p = dst + GAME_PROTO_HDR_SIZE;
    p[0] = status;
    write_u16_be(p + 1, count);
    p += 3;

    for (uint16_t i = 0; i < count; i++) {
        const game_hof_entry_t *e = &entries[i];
        uint8_t nlen = (uint8_t)name_lens[i];
        write_u32_be(p + 0,  (uint32_t)e->rank);
        write_u32_be(p + 4,  (uint32_t)e->user_id);
        write_u32_be(p + 8,  (uint32_t)e->kills);
        write_u32_be(p + 12, (uint32_t)e->deaths);
        write_u32_be(p + 16, (uint32_t)e->best_score);
        p[20] = nlen;
        memcpy(p + 21, e->username, nlen);
        p += 21u + nlen;
    }
    return (int)(GAME_PROTO_HDR_SIZE + payload_len);
}