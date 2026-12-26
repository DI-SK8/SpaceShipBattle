#define _POSIX_C_SOURCE 200112L

#include "config/config.h"
#include "db_auth.h"
#include "db_hof.h"
#include "db_init.h"
#include "db_stats.h"
#include "protocol/game_protocol.h"
#include "gameMotors/game_world.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <sqlite3.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef DB_PATH
#define DB_PATH "/home/client/spaceship_server/data/spaceship.db"
#endif

#ifndef SCHEMA_PATH
#define SCHEMA_PATH "sql/schema.sql"
#endif

#ifndef SERVER_HOST
#define SERVER_HOST "0.0.0.0"
#endif

#ifndef SERVER_PORT
#define SERVER_PORT 6000
#endif

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define MAX_CLIENTS       GAME_PROTO_MAX_SHIPS
#define MAX_FRAME_BYTES   65536u
#define RECV_BUF_CAP      131072u
#define SEND_BUF_CAP      262144u
#define MAX_USER_LEN      64
#define MAX_PASS_LEN      128

typedef enum {
    SRV_STATE_LOGIN = 0,
    SRV_STATE_LOBBY,
    SRV_STATE_GAME
} server_state_t;

typedef struct {
    int            active;
    int            fd;
    server_state_t state;
    int            user_id;
    ship_config_t  cfg;
    int            kills;
    int            deaths;
    uint8_t        recv_buf[RECV_BUF_CAP];
    size_t         recv_len;
    uint8_t        send_buf[SEND_BUF_CAP];
    size_t         send_len;
} client_slot_t;

static volatile sig_atomic_t g_running = 1;

static void handle_sigint(int sig) {
    (void)sig;
    g_running = 0;
}

static uint64_t now_us(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t)tv.tv_sec * 1000000ULL + (uint64_t)tv.tv_usec;
}

static int set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static int queue_send(client_slot_t *c, const void *buf, size_t n) {
    if (!c || !c->active || c->fd < 0 || n == 0) return 0;
    if (c->send_len + n > SEND_BUF_CAP) {
        return -1;
    }
    memcpy(c->send_buf + c->send_len, buf, n);
    c->send_len += n;
    return 0;
}

static int flush_client_send(client_slot_t *c) {
    if (!c || !c->active || c->fd < 0 || c->send_len == 0) return 0;

    size_t done = 0;
    while (done < c->send_len) {
        ssize_t s = send(c->fd, c->send_buf + done, c->send_len - done, MSG_NOSIGNAL);
        if (s < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            return -1;
        }
        if (s == 0) break;
        done += (size_t)s;
    }

    if (done > 0 && done < c->send_len) {
        memmove(c->send_buf, c->send_buf + done, c->send_len - done);
    }
    c->send_len -= done;
    return 0;
}

static int send_json_frame(client_slot_t *c, const char *json) {
    size_t len = strlen(json);
    if (len > MAX_FRAME_BYTES) return -1;
    uint32_t net_len = htonl((uint32_t)len);
    if (queue_send(c, &net_len, sizeof(net_len)) != 0) return -1;
    if (queue_send(c, json, len) != 0) return -1;
    return flush_client_send(c);
}

static const char *find_json_key(const char *json, const char *key) {
    char pattern[128];
    int n = snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    if (n <= 0 || (size_t)n >= sizeof(pattern)) return NULL;

    const char *p = json;
    while ((p = strstr(p, pattern)) != NULL) {
        const char *q = p + (size_t)n;
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q == ':') return q + 1;
        p = q;
    }
    return NULL;
}

static int json_extract_string(const char *json, const char *key, char *out, size_t out_size) {
    const char *p = find_json_key(json, key);
    if (!p) return 0;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return 0;
    p++;

    size_t i = 0;
    while (*p && *p != '"' && i + 1 < out_size) {
        if (*p == '\\' && p[1] != '\0') p++;
        out[i++] = *p++;
    }
    out[i] = '\0';
    return (*p == '"');
}

static int json_extract_int(const char *json, const char *key, int *out) {
    const char *p = find_json_key(json, key);
    if (!p) return 0;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;

    char *end = NULL;
    errno = 0;
    long val = strtol(p, &end, 10);
    if (end == p || errno == ERANGE) return 0;
    *out = (int)val;
    return 1;
}

static const char *auth_status_name(auth_status_t st) {
    switch (st) {
        case AUTH_OK_LOGIN:                return "AUTH_OK_LOGIN";
        case AUTH_OK_CREATED:              return "AUTH_OK_CREATED";
        case AUTH_ERR_INVALID_CREDENTIALS: return "AUTH_ERR_INVALID_CREDENTIALS";
        case AUTH_ERR_BAD_INPUT:           return "AUTH_ERR_BAD_INPUT";
        case AUTH_ERR_DB:                  return "AUTH_ERR_DB";
        default:                           return "UNKNOWN";
    }
}

static int create_listen_socket(const char *host, uint16_t port) {
    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%u", (unsigned)port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags    = AI_PASSIVE;

    const char *node = (host && strcmp(host, "0.0.0.0") != 0) ? host : NULL;
    struct addrinfo *res = NULL;
    int gai = getaddrinfo(node, port_str, &hints, &res);
    if (gai != 0 || !res) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(gai));
        return -1;
    }

    int listen_fd = -1;
    for (struct addrinfo *rp = res; rp != NULL; rp = rp->ai_next) {
        int fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (fd < 0) continue;

        int opt = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

        if (bind(fd, rp->ai_addr, rp->ai_addrlen) == 0) {
            if (listen(fd, 16) == 0) {
                listen_fd = fd;
                break;
            }
        }
        close(fd);
    }

    freeaddrinfo(res);
    if (listen_fd < 0) {
        perror("bind/listen");
    }
    return listen_fd;
}

static void set_tcp_nodelay(int fd) {
    int flag = 1;
    if (setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag)) != 0) {
        perror("setsockopt TCP_NODELAY");
    }
}

static void load_user_stats_counts(sqlite3 *db, client_slot_t *c) {
    c->kills = 0;
    c->deaths = 0;

    const char *sql =
        "SELECT COALESCE(kills, 0), COALESCE(deaths, 0)"
        " FROM player_stats WHERE user_id = ?1 LIMIT 1;";
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, c->user_id);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            c->kills  = sqlite3_column_int(stmt, 0);
            c->deaths = sqlite3_column_int(stmt, 1);
        }
        sqlite3_finalize(stmt);
    }
}

static void apply_combat_delta_db(sqlite3 *db, int user_id, int kills_delta, int deaths_delta) {
    if (!db || user_id <= 0 || (kills_delta == 0 && deaths_delta == 0)) return;

    const char *sql =
        "INSERT INTO player_stats (user_id, kills, deaths, games_played, updated_at)"
        " VALUES (?1, ?2, ?3, 0, CURRENT_TIMESTAMP)"
        " ON CONFLICT(user_id) DO UPDATE SET"
        "   kills = kills + excluded.kills,"
        "   deaths = deaths + excluded.deaths,"
        "   updated_at = CURRENT_TIMESTAMP;";

    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        fprintf(stderr, "apply_combat_delta_db prepare: %s\n", sqlite3_errmsg(db));
        return;
    }
    sqlite3_bind_int(stmt, 1, user_id);
    sqlite3_bind_int(stmt, 2, kills_delta);
    sqlite3_bind_int(stmt, 3, deaths_delta);
    if (sqlite3_step(stmt) != SQLITE_DONE) {
        fprintf(stderr, "apply_combat_delta_db step: %s\n", sqlite3_errmsg(db));
    }
    sqlite3_finalize(stmt);
}

static void disconnect_client(sqlite3 *db, game_world_t *world, client_slot_t *c) {
    if (!c || !c->active) return;
    if (c->state == SRV_STATE_GAME && c->user_id > 0) {
        game_world_remove_ship(world, c->user_id, 1);
        apply_combat_delta_db(db, c->user_id, 0, 1);
    }
    printf("Client deconnecte (user_id=%d)\n", c->user_id);
    fflush(stdout);
    if (c->fd >= 0) close(c->fd);
    memset(c, 0, sizeof(*c));
    c->fd = -1;
}

static void handle_auth_frame(sqlite3 *db, client_slot_t *c, const char *payload) {
    char type[32] = {0};
    char username[MAX_USER_LEN] = {0};
    char password[MAX_PASS_LEN] = {0};
    char resp[512];

    json_extract_string(payload, "type", type, sizeof(type));
    if (strcmp(type, "AUTH_REQ") != 0 ||
        !json_extract_string(payload, "username", username, sizeof(username)) ||
        !json_extract_string(payload, "password", password, sizeof(password))) {
        send_json_frame(c, "{\"type\":\"AUTH_RESP\",\"status\":\"AUTH_ERR_BAD_INPUT\",\"user_id\":-1}");
        return;
    }

    int user_id = -1;
    auth_status_t st = db_auth_login_or_register(db, username, password, &user_id);

    if (st == AUTH_OK_LOGIN || st == AUTH_OK_CREATED) {
        c->user_id = user_id;
        c->state = SRV_STATE_LOBBY;
        load_user_stats_counts(db, c);

        ship_config_t cfg;
        memset(&cfg, 0, sizeof(cfg));
        cfg.propulsion = 3; cfg.inertia_control = 3; cfg.torpedo_speed = 3;
        cfg.torpedo_range = 3; cfg.fire_rate = 3; cfg.torpedo_power = 3;
        cfg.shield_power = 3; cfg.shield_recharge = 3; cfg.skin_index = 0;

        if (db_stats_load(db, user_id, &cfg) == 0) {
            c->cfg = cfg;
            snprintf(resp, sizeof(resp),
                     "{\"type\":\"AUTH_RESP\",\"status\":\"%s\",\"user_id\":%d,"
                     "\"config\":{\"propulsion\":%d,\"inertia_control\":%d,"
                     "\"torpedo_speed\":%d,\"torpedo_range\":%d,\"fire_rate\":%d,"
                     "\"torpedo_power\":%d,\"shield_power\":%d,\"shield_recharge\":%d,"
                     "\"skin_index\":%d}}",
                     auth_status_name(st), user_id,
                     cfg.propulsion, cfg.inertia_control, cfg.torpedo_speed,
                     cfg.torpedo_range, cfg.fire_rate, cfg.torpedo_power,
                     cfg.shield_power, cfg.shield_recharge, cfg.skin_index);
            send_json_frame(c, resp);
            return;
        }
    }

    snprintf(resp, sizeof(resp),
             "{\"type\":\"AUTH_RESP\",\"status\":\"%s\",\"user_id\":%d}",
             auth_status_name(st), user_id);
    send_json_frame(c, resp);
}

static void handle_stats_frame(sqlite3 *db, client_slot_t *c, const char *payload) {
    if (c->user_id <= 0) {
        send_json_frame(c, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_ERR_INVALID\"}");
        return;
    }

    const char *keys[8] = {
        "propulsion", "inertia_control", "torpedo_speed", "torpedo_range",
        "fire_rate", "torpedo_power", "shield_power", "shield_recharge"
    };
    int vals[8] = {0};
    int sum = 0;
    for (int i = 0; i < 8; i++) {
        if (!json_extract_int(payload, keys[i], &vals[i]) || vals[i] < 1 || vals[i] > 5) {
            send_json_frame(c, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_ERR_INVALID\"}");
            return;
        }
        sum += vals[i];
    }
    int skin_index = 0;
    if (!json_extract_int(payload, "skin_index", &skin_index) || skin_index < 0 || skin_index > 15 || sum != 24) {
        send_json_frame(c, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_ERR_INVALID\"}");
        return;
    }

    ship_config_t cfg = {
        .propulsion = vals[0], .inertia_control = vals[1], .torpedo_speed = vals[2],
        .torpedo_range = vals[3], .fire_rate = vals[4], .torpedo_power = vals[5],
        .shield_power = vals[6], .shield_recharge = vals[7], .skin_index = skin_index
    };
    if (db_stats_save(db, c->user_id, &cfg) != 0) {
        send_json_frame(c, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_ERR_DB\"}");
        return;
    }
    c->cfg = cfg;
    send_json_frame(c, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_OK\"}");
}

static void handle_hof_frame(sqlite3 *db, client_slot_t *c, const char *payload) {
    int limit = 10;
    json_extract_int(payload, "limit", &limit);
    if (limit < 1) limit = 1;
    if (limit > HOF_MAX_ENTRIES) limit = HOF_MAX_ENTRIES;

    hof_entry_t entries[HOF_MAX_ENTRIES];
    int count = 0;
    if (db_hof_top(db, limit, entries, HOF_MAX_ENTRIES, &count) != 0) {
        send_json_frame(c, "{\"type\":\"HOF_RESP\",\"status\":\"HOF_ERR_DB\",\"entries\":[]}");
        return;
    }

    char resp[8192];
    size_t pos = (size_t)snprintf(resp, sizeof(resp), "{\"type\":\"HOF_RESP\",\"status\":\"HOF_OK\",\"entries\":[");
    for (int i = 0; i < count && pos + 256 < sizeof(resp); i++) {
        char safe_user[HOF_USERNAME_MAX * 2] = {0};
        size_t j = 0;
        for (const char *p = entries[i].username; *p && j + 2 < sizeof(safe_user); p++) {
            if (*p == '"' || *p == '\\') safe_user[j++] = '\\';
            safe_user[j++] = *p;
        }
        pos += (size_t)snprintf(
            resp + pos, sizeof(resp) - pos,
            "%s{\"rank\":%d,\"user_id\":%d,\"username\":\"%s\",\"kills\":%d,\"deaths\":%d,\"best_score\":%d}",
            (i > 0) ? "," : "",
            entries[i].rank, entries[i].user_id, safe_user,
            entries[i].kills, entries[i].deaths, entries[i].best_score
        );
    }
    snprintf(resp + pos, sizeof(resp) - pos, "]}");
    send_json_frame(c, resp);
}

static void enter_game_state(sqlite3 *db, game_world_t *world, client_slot_t *c) {
    c->state = SRV_STATE_GAME;
    if (c->user_id > 0) {
        load_user_stats_counts(db, c);
        game_world_add_or_respawn_ship(
            world, c->user_id, &c->cfg, c->kills, c->deaths, 0, 0
        );
    }
    queue_send(c, "STATE:GAME\n", 11);
    flush_client_send(c);
}

static void leave_game_state(sqlite3 *db, game_world_t *world, client_slot_t *c, int count_as_death) {
    if (c->user_id > 0) {
        game_world_remove_ship(world, c->user_id, count_as_death);
        if (count_as_death) {
            apply_combat_delta_db(db, c->user_id, 0, 1);
        }
    }
    c->state = SRV_STATE_LOBBY;
}

static int process_client_buffer(sqlite3 *db, game_world_t *world, client_slot_t *c) {
    while (c->recv_len > 0) {
        /* 1. Trame binaire SSB1 */
        if (c->recv_len >= 8u) {
            game_pkt_hdr_t hdr;
            if (game_proto_read_header(c->recv_buf, c->recv_len, &hdr) == 0 &&
                hdr.payload_len <= GAME_PROTO_MAX_FRAME) {
                size_t total = 8u + (size_t)hdr.payload_len;
                if (total > RECV_BUF_CAP) return -1;
                if (c->recv_len < total) break;

                if (hdr.type == GAME_MSG_INPUT_STATE && c->state == SRV_STATE_GAME) {
                    game_input_state_t inp;
                    if (game_proto_decode_input(c->recv_buf + 8u, hdr.payload_len, &inp) == 0) {
                        game_world_apply_input(world, c->user_id, &inp);
                    }
                }
                memmove(c->recv_buf, c->recv_buf + total, c->recv_len - total);
                c->recv_len -= total;
                continue;
            }
        }

        /* 2. Trame JSON prefixee par !I */
        if (c->recv_len >= 4u) {
            uint32_t net_len = 0;
            memcpy(&net_len, c->recv_buf, 4u);
            uint32_t len = ntohl(net_len);
            if (len > 0 && len <= MAX_FRAME_BYTES && c->recv_len >= 4u + len && c->recv_buf[4] == '{') {
                char *json = malloc((size_t)len + 1u);
                if (!json) return -1;
                memcpy(json, c->recv_buf + 4u, len);
                json[len] = '\0';

                char type[32] = {0};
                json_extract_string(json, "type", type, sizeof(type));

                if (c->state == SRV_STATE_LOGIN) {
                    handle_auth_frame(db, c, json);
                } else if (strcmp(type, "HOF_REQ") == 0) {
                    handle_hof_frame(db, c, json);
                } else {
                    handle_stats_frame(db, c, json);
                }
                free(json);

                size_t total = 4u + (size_t)len;
                memmove(c->recv_buf, c->recv_buf + total, c->recv_len - total);
                c->recv_len -= total;
                continue;
            }
        }

        /* 3. Commande texte terminee par \n */
        uint8_t *nl = memchr(c->recv_buf, '\n', c->recv_len);
        if (!nl) break;

        size_t line_len = (size_t)(nl - c->recv_buf);
        char line[256];
        size_t copy_len = (line_len < sizeof(line) - 1u) ? line_len : (sizeof(line) - 1u);
        memcpy(line, c->recv_buf, copy_len);
        line[copy_len] = '\0';

        memmove(c->recv_buf, nl + 1, c->recv_len - (line_len + 1u));
        c->recv_len -= (line_len + 1u);

        if (strcmp(line, "QUIT") == 0) {
            return -1;
        } else if (strcmp(line, "STATE:LOGIN") == 0) {
            if (c->state == SRV_STATE_GAME) leave_game_state(db, world, c, 1);
            c->user_id = -1;
            c->state = SRV_STATE_LOGIN;
        } else if (strcmp(line, "STATE:LOBBY") == 0) {
            if (c->state == SRV_STATE_GAME) leave_game_state(db, world, c, 0);
            else c->state = SRV_STATE_LOBBY;
        } else if (strcmp(line, "STATE:GAME") == 0) {
            enter_game_state(db, world, c);
        }
    }
    return 0;
}

static void broadcast_game_world(sqlite3 *db, game_world_t *world, client_slot_t *clients) {
    for (uint32_t i = 0; i < world->died_count; i++) {
        const game_player_died_t *ev = &world->died_events[i];
        apply_combat_delta_db(db, ev->victim_id, 0, 1);

        if (ev->killer_id > 0) {
            apply_combat_delta_db(db, ev->killer_id, 1, 0);
        }

        uint8_t pkt[32];
        int pkt_len = game_proto_encode_player_died(pkt, sizeof(pkt), ev);
        if (pkt_len > 0) {
            for (int k = 0; k < MAX_CLIENTS; k++) {
                if (clients[k].active && clients[k].state == SRV_STATE_GAME) {
                    if (queue_send(&clients[k], pkt, (size_t)pkt_len) != 0) {
                        disconnect_client(db, world, &clients[k]);
                    }
                }
            }
        }

        for (int k = 0; k < MAX_CLIENTS; k++) {
            if (clients[k].active && clients[k].user_id == ev->victim_id && clients[k].state == SRV_STATE_GAME) {
                clients[k].state = SRV_STATE_LOBBY;
            }
        }
    }
    game_world_clear_events(world);

    game_snapshot_hdr_t sh;
    game_ship_state_t ships[GAME_PROTO_MAX_SHIPS];
    game_torpedo_state_t torps[GAME_PROTO_MAX_TORPS];
    game_world_build_snapshot(world, &sh, ships, torps);

    if (sh.ship_count == 0) return;

    uint8_t snap_buf[GAME_PROTO_MAX_FRAME + 16u];
    int snap_len = game_proto_encode_snapshot(snap_buf, sizeof(snap_buf), &sh, ships, torps);
    if (snap_len <= 0) return;

    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (clients[k].active && clients[k].state == SRV_STATE_GAME) {
            if (queue_send(&clients[k], snap_buf, (size_t)snap_len) != 0) {
                disconnect_client(db, world, &clients[k]);
            }
        }
    }
}

int main(void) {
    signal(SIGINT, handle_sigint);
    signal(SIGPIPE, SIG_IGN);

    sqlite3 *db = NULL;
    if (sqlite3_open(DB_PATH, &db) != SQLITE_OK) {
        fprintf(stderr, "SQLite open (%s): %s\n", DB_PATH, db ? sqlite3_errmsg(db) : "err");
        if (db) sqlite3_close(db);
        return 1;
    }

    if (db_init_verify_schema(db, SCHEMA_PATH) != 0) {
        sqlite3_close(db);
        return 1;
    }

    int listen_fd = create_listen_socket(SERVER_HOST, (uint16_t)SERVER_PORT);
    if (listen_fd < 0) {
        sqlite3_close(db);
        return 1;
    }
    set_nonblocking(listen_fd);

    client_slot_t clients[MAX_CLIENTS];
    for (int i = 0; i < MAX_CLIENTS; i++) {
        memset(&clients[i], 0, sizeof(clients[i]));
        clients[i].fd = -1;
    }

    game_world_t world;
    game_world_init(&world);

    const uint64_t tick_us = 1000000ULL / 60ULL;
    const uint64_t snap_us = 1000000ULL / 20ULL;
    uint64_t last_tick = now_us();
    uint64_t last_snap = last_tick;

    printf("Serveur en ecoute sur %s:%d (DB: %s)\n", SERVER_HOST, SERVER_PORT, DB_PATH);
    fflush(stdout);

    while (g_running) {
        fd_set readfds, writefds;
        FD_ZERO(&readfds);
        FD_ZERO(&writefds);
        int max_fd = -1;

        if (listen_fd >= 0 && listen_fd < FD_SETSIZE) {
            FD_SET(listen_fd, &readfds);
            max_fd = listen_fd;
        }

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (clients[i].active && clients[i].fd >= 0 && clients[i].fd < FD_SETSIZE) {
                FD_SET(clients[i].fd, &readfds);
                if (clients[i].send_len > 0) {
                    FD_SET(clients[i].fd, &writefds);
                }
                if (clients[i].fd > max_fd) max_fd = clients[i].fd;
            }
        }

        struct timeval tv = {0, 10000};
        int sel = select(max_fd + 1, &readfds, &writefds, NULL, &tv);
        if (sel < 0) {
            if (errno == EINTR) continue;
            perror("select");
            break;
        }

        if (sel > 0 && listen_fd >= 0 && FD_ISSET(listen_fd, &readfds)) {
            int cfd = accept(listen_fd, NULL, NULL);
            if (cfd >= 0) {
                set_tcp_nodelay(cfd);
                set_nonblocking(cfd);
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++) {
                    if (!clients[i].active) { slot = i; break; }
                }
                if (slot >= 0 && cfd < FD_SETSIZE) {
                    clients[slot].active = 1;
                    clients[slot].fd = cfd;
                    clients[slot].state = SRV_STATE_LOGIN;
                    clients[slot].user_id = -1;
                    clients[slot].recv_len = 0;
                    clients[slot].send_len = 0;
                } else {
                    close(cfd);
                }
            }
        }

        for (int i = 0; i < MAX_CLIENTS; i++) {
            client_slot_t *c = &clients[i];
            if (!c->active) continue;

            if (FD_ISSET(c->fd, &readfds)) {
                if (c->recv_len >= RECV_BUF_CAP) {
                    disconnect_client(db, &world, c);
                    continue;
                }
                ssize_t r = recv(c->fd, c->recv_buf + c->recv_len, RECV_BUF_CAP - c->recv_len, 0);
                if (r <= 0) {
                    if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
                        /* rien a lire */
                    } else {
                        disconnect_client(db, &world, c);
                        continue;
                    }
                } else {
                    c->recv_len += (size_t)r;
                    if (process_client_buffer(db, &world, c) != 0) {
                        disconnect_client(db, &world, c);
                        continue;
                    }
                }
            }

            if (c->active && FD_ISSET(c->fd, &writefds)) {
                if (flush_client_send(c) != 0) {
                    disconnect_client(db, &world, c);
                }
            }
        }

        uint64_t t = now_us();
        int catchup = 0;
        while (t - last_tick >= tick_us && catchup < 5) {
            game_world_step(&world, 1.0f / 60.0f);
            last_tick += tick_us;
            catchup++;
        }
        if (t - last_tick >= tick_us) {
            last_tick = t;
        }

        if (t - last_snap >= snap_us) {
            broadcast_game_world(db, &world, clients);
            for (int i = 0; i < MAX_CLIENTS; i++) {
                if (clients[i].active && clients[i].send_len > 0) {
                    if (flush_client_send(&clients[i]) != 0) {
                        disconnect_client(db, &world, &clients[i]);
                    }
                }
            }
            last_snap = t;
        }
    }

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active) disconnect_client(db, &world, &clients[i]);
    }
    if (listen_fd >= 0) close(listen_fd);
    sqlite3_close(db);
    return 0;
}