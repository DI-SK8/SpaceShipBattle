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

#define MAX_CLIENTS   GAME_PROTO_MAX_SHIPS
#define RECV_BUF_CAP  131072u
#define SEND_BUF_CAP  262144u

typedef enum {
    SRV_STATE_LOGIN = GAME_STATE_LOGIN,
    SRV_STATE_LOBBY = GAME_STATE_LOBBY,
    SRV_STATE_GAME  = GAME_STATE_GAME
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
    if (c->send_len + n > SEND_BUF_CAP) return -1;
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

static uint8_t auth_status_to_wire(auth_status_t st) {
    switch (st) {
        case AUTH_OK_LOGIN:                return GAME_AUTH_OK_LOGIN;
        case AUTH_OK_CREATED:              return GAME_AUTH_OK_CREATED;
        case AUTH_ERR_INVALID_CREDENTIALS: return GAME_AUTH_ERR_INVALID_CREDS;
        case AUTH_ERR_BAD_INPUT:           return GAME_AUTH_ERR_BAD_INPUT;
        case AUTH_ERR_DB:                  return GAME_AUTH_ERR_DB;
        default:                           return GAME_AUTH_ERR_BAD_INPUT;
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
    if (listen_fd < 0) perror("bind/listen");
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

static int count_active_game_ships(const client_slot_t *clients) {
    int count = 0;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active && clients[i].state == SRV_STATE_GAME && clients[i].user_id > 0) {
            count++;
        }
    }
    return count;
}

static void leave_game_state(
    sqlite3 *db,
    game_world_t *world,
    const client_slot_t *clients,
    client_slot_t *c,
    int force_death_if_not_alone
) {
    server_state_t prev_state = c->state;
    c->state = SRV_STATE_LOBBY; 

    if (prev_state == SRV_STATE_GAME && c->user_id > 0) {
        int active_count = count_active_game_ships(clients);
        int count_as_death = (force_death_if_not_alone && active_count > 1) ? 1 : 0;
        game_world_remove_ship(world, c->user_id, count_as_death);
        if (count_as_death) {
            apply_combat_delta_db(db, c->user_id, 0, 1);
            c->deaths += 1;
        }
    }
}

static void disconnect_client(sqlite3 *db, game_world_t *world, const client_slot_t *clients, client_slot_t *c) {
    if (!c || !c->active) return;
    if (c->state == SRV_STATE_GAME && c->user_id > 0) {
        leave_game_state(db, world, clients, c, 1);
    }
    printf("Client deconnecte (user_id=%d)\n", c->user_id);
    fflush(stdout);
    if (c->fd >= 0) close(c->fd);
    memset(c, 0, sizeof(*c));
    c->fd = -1;
}

static int send_state_ack(client_slot_t *c, uint8_t state) {
    uint8_t pkt[16];
    int n = game_proto_encode_set_state(pkt, sizeof(pkt), state);
    if (n <= 0) return -1;
    if (queue_send(c, pkt, (size_t)n) != 0) return -1;
    return flush_client_send(c);
}

static void handle_auth_req_bin(sqlite3 *db, client_slot_t *c, const uint8_t *payload, size_t len) {
    game_auth_req_t req;
    game_auth_resp_t resp;
    memset(&resp, 0, sizeof(resp));
    resp.user_id = -1;

    if (game_proto_decode_auth_req(payload, len, &req) != 0) {
        resp.status = GAME_AUTH_ERR_BAD_INPUT;
    } else {
        int user_id = -1;
        auth_status_t st = db_auth_login_or_register(db, req.username, req.password, &user_id);
        resp.status = auth_status_to_wire(st);
        resp.user_id = user_id;

        if (st == AUTH_OK_LOGIN || st == AUTH_OK_CREATED) {
            c->user_id = user_id;
            c->state = SRV_STATE_LOBBY;
            load_user_stats_counts(db, c);

            ship_config_t cfg = {
                .propulsion = 3, .inertia_control = 3, .torpedo_speed = 3,
                .torpedo_range = 3, .fire_rate = 3, .torpedo_power = 3,
                .shield_power = 3, .shield_recharge = 3, .skin_index = 0
            };
            if (db_stats_load(db, user_id, &cfg) == 0) {
                c->cfg = cfg;
            }
            resp.kills = c->kills;
            resp.deaths = c->deaths;
            resp.skin_index = (uint8_t)c->cfg.skin_index;
            resp.stats[0] = (uint8_t)c->cfg.propulsion;
            resp.stats[1] = (uint8_t)c->cfg.inertia_control;
            resp.stats[2] = (uint8_t)c->cfg.torpedo_speed;
            resp.stats[3] = (uint8_t)c->cfg.torpedo_range;
            resp.stats[4] = (uint8_t)c->cfg.fire_rate;
            resp.stats[5] = (uint8_t)c->cfg.torpedo_power;
            resp.stats[6] = (uint8_t)c->cfg.shield_power;
            resp.stats[7] = (uint8_t)c->cfg.shield_recharge;
        }
    }

    uint8_t pkt[64];
    int n = game_proto_encode_auth_resp(pkt, sizeof(pkt), &resp);
    if (n > 0) {
        queue_send(c, pkt, (size_t)n);
        flush_client_send(c);
    }
}

static void handle_stats_submit_bin(sqlite3 *db, client_slot_t *c, const uint8_t *payload, size_t len) {
    game_stats_submit_t req;
    uint8_t status = GAME_STATS_ERR_INVALID;

    if (c->user_id > 0 && game_proto_decode_stats_submit(payload, len, &req) == 0) {
        int sum = 0;
        int ok = (req.skin_index <= 15u);
        for (int i = 0; i < 8 && ok; i++) {
            if (req.stats[i] < 1u || req.stats[i] > 5u) ok = 0;
            sum += req.stats[i];
        }
        if (ok && sum == 24) {
            ship_config_t cfg = {
                .propulsion = req.stats[0], .inertia_control = req.stats[1],
                .torpedo_speed = req.stats[2], .torpedo_range = req.stats[3],
                .fire_rate = req.stats[4], .torpedo_power = req.stats[5],
                .shield_power = req.stats[6], .shield_recharge = req.stats[7],
                .skin_index = req.skin_index
            };
            if (db_stats_save(db, c->user_id, &cfg) == 0) {
                c->cfg = cfg;
                status = GAME_STATS_OK;
            } else {
                status = GAME_STATS_ERR_DB;
            }
        }
    }

    uint8_t pkt[16];
    int n = game_proto_encode_stats_resp(pkt, sizeof(pkt), status);
    if (n > 0) {
        queue_send(c, pkt, (size_t)n);
        flush_client_send(c);
    }
}

static void handle_hof_req_bin(sqlite3 *db, client_slot_t *c, const uint8_t *payload, size_t len) {
    game_hof_req_t req = { .limit = 10 };
    game_proto_decode_hof_req(payload, len, &req);

    int limit = (int)req.limit;
    if (limit < 1) limit = 1;
    if (limit > HOF_MAX_ENTRIES) limit = HOF_MAX_ENTRIES;
    if (limit > (int)GAME_PROTO_MAX_HOF) limit = (int)GAME_PROTO_MAX_HOF;

    hof_entry_t db_entries[HOF_MAX_ENTRIES];
    int count = 0;
    if (db_hof_top(db, limit, db_entries, HOF_MAX_ENTRIES, &count) != 0) {
        uint8_t pkt[16];
        int n = game_proto_encode_hof_resp(pkt, sizeof(pkt), GAME_HOF_ERR_DB, NULL, 0);
        if (n > 0) {
            queue_send(c, pkt, (size_t)n);
            flush_client_send(c);
        }
        return;
    }

    game_hof_entry_t wire_entries[GAME_PROTO_MAX_HOF];
    uint16_t wire_count = (count < (int)GAME_PROTO_MAX_HOF) ? (uint16_t)count : (uint16_t)GAME_PROTO_MAX_HOF;
    for (uint16_t i = 0; i < wire_count; i++) {
        wire_entries[i].rank = db_entries[i].rank;
        wire_entries[i].user_id = db_entries[i].user_id;
        wire_entries[i].kills = db_entries[i].kills;
        wire_entries[i].deaths = db_entries[i].deaths;
        wire_entries[i].best_score = db_entries[i].best_score;
        snprintf(wire_entries[i].username, sizeof(wire_entries[i].username), "%s", db_entries[i].username);
    }

    uint8_t pkt[GAME_PROTO_MAX_FRAME + 16u];
    int n = game_proto_encode_hof_resp(pkt, sizeof(pkt), GAME_HOF_OK, wire_entries, wire_count);
    if (n > 0) {
        queue_send(c, pkt, (size_t)n);
        flush_client_send(c);
    }
}

static int process_client_buffer(
    sqlite3 *db,
    game_world_t *world,
    const client_slot_t *clients,
    client_slot_t *c
) {
    while (c->recv_len >= GAME_PROTO_HDR_SIZE) {
        game_pkt_hdr_t hdr;
        if (game_proto_read_header(c->recv_buf, c->recv_len, &hdr) != 0) {
            return -1;
        }
        if (hdr.payload_len > GAME_PROTO_MAX_FRAME) {
            return -1;
        }

        size_t total = GAME_PROTO_HDR_SIZE + (size_t)hdr.payload_len;
        if (total > RECV_BUF_CAP) return -1;
        if (c->recv_len < total) break;

        const uint8_t *payload = c->recv_buf + GAME_PROTO_HDR_SIZE;

        if (hdr.type == GAME_MSG_QUIT) {
            return -1;
        }

        if (hdr.type == GAME_MSG_AUTH_REQ) {
            handle_auth_req_bin(db, c, payload, hdr.payload_len);
        } else if (c->user_id <= 0) {
            /* Refus strict de tout message avant authentification */
            return -1;
        } else if (hdr.type == GAME_MSG_SET_STATE) {
            game_set_state_t st;
            if (game_proto_decode_set_state(payload, hdr.payload_len, &st) != 0) return -1;
            if (st.state == GAME_STATE_LOGIN) {
                if (c->state == SRV_STATE_GAME) leave_game_state(db, world, clients, c, 1);
                c->user_id = -1;
                c->state = SRV_STATE_LOGIN;
                send_state_ack(c, GAME_STATE_LOGIN);
            } else if (st.state == GAME_STATE_LOBBY) {
                if (c->state == SRV_STATE_GAME) leave_game_state(db, world, clients, c, 1);
                else c->state = SRV_STATE_LOBBY;
                send_state_ack(c, GAME_STATE_LOBBY);
            } else if (st.state == GAME_STATE_GAME) {
                c->state = SRV_STATE_GAME;
                load_user_stats_counts(db, c);
                game_world_add_or_respawn_ship(
                    world, c->user_id, &c->cfg, c->kills, c->deaths, 0, 0
                );
                send_state_ack(c, GAME_STATE_GAME);
            } else {
                return -1;
            }
        } else if (hdr.type == GAME_MSG_STATS_SUBMIT) {
            handle_stats_submit_bin(db, c, payload, hdr.payload_len);
        } else if (hdr.type == GAME_MSG_HOF_REQ) {
            handle_hof_req_bin(db, c, payload, hdr.payload_len);
        } else if (hdr.type == GAME_MSG_INPUT_STATE && c->state == SRV_STATE_GAME) {
            game_input_state_t inp;
            if (game_proto_decode_input(payload, hdr.payload_len, &inp) == 0) {
                game_world_apply_input(world, c->user_id, &inp);
            }
        }

        memmove(c->recv_buf, c->recv_buf + total, c->recv_len - total);
        c->recv_len -= total;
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
                        disconnect_client(db, world, clients, &clients[k]);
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
                disconnect_client(db, world, clients, &clients[k]);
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

    printf("Serveur SSB1 en ecoute sur %s:%d (DB: %s)\n", SERVER_HOST, SERVER_PORT, DB_PATH);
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
                if (clients[i].send_len > 0) FD_SET(clients[i].fd, &writefds);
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
                    disconnect_client(db, &world, clients, c);
                    continue;
                }
                ssize_t r = recv(c->fd, c->recv_buf + c->recv_len, RECV_BUF_CAP - c->recv_len, 0);
                if (r <= 0) {
                    if (!(r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))) {
                        disconnect_client(db, &world, clients, c);
                        continue;
                    }
                } else {
                    c->recv_len += (size_t)r;
                    if (process_client_buffer(db, &world, clients, c) != 0) {
                        disconnect_client(db, &world, clients, c);
                        continue;
                    }
                }
            }

            if (c->active && FD_ISSET(c->fd, &writefds)) {
                if (flush_client_send(c) != 0) {
                    disconnect_client(db, &world, clients, c);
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
        if (t - last_tick >= tick_us) last_tick = t;

        if (t - last_snap >= snap_us) {
            broadcast_game_world(db, &world, clients);
            for (int i = 0; i < MAX_CLIENTS; i++) {
                if (clients[i].active && clients[i].send_len > 0) {
                    if (flush_client_send(&clients[i]) != 0) {
                        disconnect_client(db, &world, clients, &clients[i]);
                    }
                }
            }
            last_snap = t;
        }
    }

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active) disconnect_client(db, &world, clients, &clients[i]);
    }
    if (listen_fd >= 0) close(listen_fd);
    sqlite3_close(db);
    return 0;
}