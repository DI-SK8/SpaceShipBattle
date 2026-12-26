#define _POSIX_C_SOURCE 200112L

#include "config/config.h"
#include "db_auth.h"
#include "db_hof.h"
#include "db_init.h"
#include "db_stats.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <signal.h>
#include <sqlite3.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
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

#define MAX_FRAME_BYTES 65536u
#define MAX_USER_LEN    64
#define MAX_PASS_LEN    128

typedef enum {
    SRV_STATE_LOGIN = 0,
    SRV_STATE_LOBBY,
    SRV_STATE_GAME,
    SRV_STATE_QUIT
} server_state_t;

static volatile sig_atomic_t g_running = 1;

static void handle_sigint(int sig) {
    (void)sig;
    g_running = 0;
}

static int recv_exact(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    size_t done = 0;

    while (done < n) {
        ssize_t r = recv(fd, p + done, n - done, 0);
        if (r == 0) return 0;
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        done += (size_t)r;
    }
    return 1;
}

static int send_exact(int fd, const void *buf, size_t n) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t done = 0;

    while (done < n) {
        ssize_t s = send(fd, p + done, n - done, 0);
        if (s < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        done += (size_t)s;
    }
    return 0;
}

static int send_frame(int fd, const char *json) {
    size_t len = strlen(json);
    if (len > MAX_FRAME_BYTES) return -1;
    uint32_t net_len = htonl((uint32_t)len);
    if (send_exact(fd, &net_len, sizeof(net_len)) != 0) return -1;
    return send_exact(fd, json, len);
}

static int json_extract_string(const char *json, const char *key, char *out, size_t out_size) {
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);

    const char *p = strstr(json, pattern);
    if (!p) return 0;
    p += strlen(pattern);
    while (*p == ' ' || *p == '\t' || *p == ':') p++;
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
    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);

    const char *p = strstr(json, pattern);
    if (!p) return 0;
    p += strlen(pattern);
    while (*p == ' ' || *p == '\t' || *p == ':') p++;

    char *end = NULL;
    long val = strtol(p, &end, 10);
    if (end == p) return 0;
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
    int listen_fd = -1;
    int opt = 1;

#ifdef GAI
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    char port_str[16];

    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    snprintf(port_str, sizeof(port_str), "%u", (unsigned)port);
    int gai_rc = getaddrinfo(host, port_str, &hints, &res);
    if (gai_rc != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(gai_rc));
        return -1;
    }

    for (struct addrinfo *rp = res; rp != NULL; rp = rp->ai_next) {
        listen_fd = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (listen_fd < 0) continue;
        setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
        if (bind(listen_fd, rp->ai_addr, rp->ai_addrlen) == 0) break;
        close(listen_fd);
        listen_fd = -1;
    }
    freeaddrinfo(res);
#else
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
    }

    listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        perror("socket");
        return -1;
    }
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        perror("bind");
        close(listen_fd);
        return -1;
    }
#endif

    if (listen_fd < 0) return -1;
    if (listen(listen_fd, 16) != 0) {
        perror("listen");
        close(listen_fd);
        return -1;
    }
    return listen_fd;
}

static void handle_client_auth_frame(sqlite3 *db, int client_fd, const char *payload, server_state_t *state, int *user_id_out) {
    char type[32] = {0};
    char username[MAX_USER_LEN] = {0};
    char password[MAX_PASS_LEN] = {0};
    char resp[512];

    json_extract_string(payload, "type", type, sizeof(type));

    if (strcmp(type, "AUTH_REQ") != 0 ||
        !json_extract_string(payload, "username", username, sizeof(username)) ||
        !json_extract_string(payload, "password", password, sizeof(password))) {
        send_frame(client_fd, "{\"type\":\"AUTH_RESP\",\"status\":\"AUTH_ERR_BAD_INPUT\",\"user_id\":-1}");
        return;
    }

    int user_id = -1;
    auth_status_t st = db_auth_login_or_register(db, username, password, &user_id);

    if (st == AUTH_OK_LOGIN || st == AUTH_OK_CREATED) {
        *user_id_out = user_id;
        *state = SRV_STATE_LOBBY;

        ship_config_t cfg;
        if (db_stats_load(db, user_id, &cfg) == 0) {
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
            send_frame(client_fd, resp);
            return;
        }
    }

    snprintf(resp, sizeof(resp),
             "{\"type\":\"AUTH_RESP\",\"status\":\"%s\",\"user_id\":%d}",
             auth_status_name(st), user_id);
    send_frame(client_fd, resp);
}

static void handle_client_stats_frame(sqlite3 *db, int client_fd, const char *payload, int session_user_id) {
    char type[32] = {0};
    json_extract_string(payload, "type", type, sizeof(type));
    printf("[LOBBY] Frame recu (user_id=%d): %s\n", session_user_id, payload);
    fflush(stdout);

    if (strcmp(type, "STATS_SUBMIT") != 0 || session_user_id <= 0) {
        send_frame(client_fd, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_ERR_INVALID\"}");
        return;
    }

    int req_user_id = -1;
    if (json_extract_int(payload, "user_id", &req_user_id) && req_user_id != session_user_id) {
        send_frame(client_fd, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_ERR_INVALID\"}");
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
            send_frame(client_fd, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_ERR_INVALID\"}");
            return;
        }
        sum += vals[i];
    }

    int skin_index = 0;
    if (!json_extract_int(payload, "skin_index", &skin_index) || skin_index < 0 || skin_index > 15) {
        send_frame(client_fd, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_ERR_INVALID\"}");
        return;
    }

    if (sum != 24) {
        send_frame(client_fd, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_ERR_INVALID\"}");
        return;
    }

    ship_config_t cfg = {
        .propulsion      = vals[0],
        .inertia_control = vals[1],
        .torpedo_speed   = vals[2],
        .torpedo_range   = vals[3],
        .fire_rate       = vals[4],
        .torpedo_power   = vals[5],
        .shield_power    = vals[6],
        .shield_recharge = vals[7],
        .skin_index      = skin_index,
    };

    if (db_stats_save(db, session_user_id, &cfg) != 0) {
        fprintf(stderr, "[LOBBY] db_stats_save echoue pour user_id=%d\n", session_user_id);
        send_frame(client_fd, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_ERR_DB\"}");
        return;
    }

    printf("[LOBBY] STATS_OK sauvegarde (user_id=%d, skin=%d)\n", session_user_id, skin_index);
    fflush(stdout);
    send_frame(client_fd, "{\"type\":\"STATS_RESP\",\"status\":\"STATS_OK\"}");
}

static void handle_client_hof_frame(sqlite3 *db, int client_fd, const char *payload) {
    int limit = 10;
    json_extract_int(payload, "limit", &limit);

    hof_entry_t entries[HOF_MAX_ENTRIES];
    int count = 0;
    if (db_hof_top(db, limit, entries, HOF_MAX_ENTRIES, &count) != 0) {
        send_frame(client_fd, "{\"type\":\"HOF_RESP\",\"status\":\"HOF_ERR_DB\",\"entries\":[]}");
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
            resp + pos,
            sizeof(resp) - pos,
            "%s{\"rank\":%d,\"user_id\":%d,\"username\":\"%s\",\"wins\":%d,\"losses\":%d,\"best_score\":%d}",
            (i > 0) ? "," : "",
            entries[i].rank,
            entries[i].user_id,
            safe_user,
            entries[i].wins,
            entries[i].losses,
            entries[i].best_score
        );
    }

    snprintf(resp + pos, sizeof(resp) - pos, "]}");
    send_frame(client_fd, resp);
}

static void handle_client_match_result_frame(sqlite3 *db, int client_fd, const char *payload, int session_user_id) {
    if (session_user_id <= 0) {
        send_frame(client_fd, "{\"type\":\"MATCH_RESP\",\"status\":\"MATCH_ERR_INVALID\"}");
        return;
    }

    int won = 0;
    int score = 0;
    json_extract_int(payload, "won", &won);
    json_extract_int(payload, "score", &score);

    if (db_hof_record_match(db, session_user_id, won ? 1 : 0, score) != 0) {
        send_frame(client_fd, "{\"type\":\"MATCH_RESP\",\"status\":\"MATCH_ERR_DB\"}");
        return;
    }

    send_frame(client_fd, "{\"type\":\"MATCH_RESP\",\"status\":\"MATCH_OK\"}");
}

static void dispatch_lobby_json_frame(sqlite3 *db, int client_fd, const char *buf, int user_id) {
    char type[32] = {0};
    json_extract_string(buf, "type", type, sizeof(type));

    if (strcmp(type, "HOF_REQ") == 0) {
        handle_client_hof_frame(db, client_fd, buf);
    } else if (strcmp(type, "MATCH_RESULT") == 0) {
        handle_client_match_result_frame(db, client_fd, buf, user_id);
    } else {
        handle_client_stats_frame(db, client_fd, buf, user_id);
    }
}

static int poll_text_commands(int client_fd, server_state_t *state, int *user_id) {
    fd_set readfds;
    FD_ZERO(&readfds);
    FD_SET(client_fd, &readfds);

    struct timeval tv = {0, 100000};
    int sel = select(client_fd + 1, &readfds, NULL, NULL, &tv);
    if (sel < 0) {
        if (errno == EINTR) return 1;
        return -1;
    }
    if (sel == 0) return 1;

    char line[256];
    ssize_t r = recv(client_fd, line, sizeof(line) - 1, 0);
    if (r <= 0) return 0;
    line[r] = '\0';

    if (strstr(line, "QUIT") != NULL) {
        *state = SRV_STATE_QUIT;
        return 0;
    }
    if (strstr(line, "STATE:LOGIN") != NULL) {
        *user_id = -1;
        *state = SRV_STATE_LOGIN;
    } else if (strstr(line, "STATE:GAME") != NULL) {
        *state = SRV_STATE_GAME;
    } else if (strstr(line, "STATE:LOBBY") != NULL) {
        *state = SRV_STATE_LOBBY;
    }
    return 1;
}

int main(void) {
    signal(SIGINT, handle_sigint);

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

    printf("Serveur en ecoute sur %s:%d (DB: %s)\n", SERVER_HOST, SERVER_PORT, DB_PATH);
    fflush(stdout);

    while (g_running) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);
        int client_fd = accept(listen_fd, (struct sockaddr *)&client_addr, &addr_len);
        if (client_fd < 0) {
            if (errno == EINTR) continue;
            perror("accept");
            break;
        }

        server_state_t state = SRV_STATE_LOGIN;
        int user_id = -1;
        int client_running = 1;

        while (g_running && client_running) {
            switch (state) {
                case SRV_STATE_LOGIN: {
                    uint32_t net_len = 0;
                    int r = recv_exact(client_fd, &net_len, sizeof(net_len));
                    if (r <= 0) {
                        client_running = 0;
                        break;
                    }
                    uint32_t len = ntohl(net_len);
                    if (len == 0 || len > MAX_FRAME_BYTES) {
                        send_frame(client_fd, "{\"type\":\"AUTH_RESP\",\"status\":\"AUTH_ERR_BAD_INPUT\",\"user_id\":-1}");
                        client_running = 0;
                        break;
                    }
                    char *buf = malloc((size_t)len + 1);
                    if (!buf) {
                        client_running = 0;
                        break;
                    }
                    if (recv_exact(client_fd, buf, len) <= 0) {
                        free(buf);
                        client_running = 0;
                        break;
                    }
                    buf[len] = '\0';
                    handle_client_auth_frame(db, client_fd, buf, &state, &user_id);
                    free(buf);
                    break;
                }

                case SRV_STATE_LOBBY: {
                    fd_set readfds;
                    FD_ZERO(&readfds);
                    FD_SET(client_fd, &readfds);
                    struct timeval tv = {0, 100000};
                    int sel = select(client_fd + 1, &readfds, NULL, NULL, &tv);
                    if (sel < 0) {
                        if (errno != EINTR) client_running = 0;
                        break;
                    }
                    if (sel == 0) break;

                    uint8_t peek[5] = {0};
                    ssize_t pr = recv(client_fd, peek, sizeof(peek), MSG_PEEK);
                    if (pr <= 0) {
                        client_running = 0;
                        break;
                    }

                    uint32_t len = ((uint32_t)peek[0] << 24) |
                                   ((uint32_t)peek[1] << 16) |
                                   ((uint32_t)peek[2] << 8)  |
                                   (uint32_t)peek[3];

                    if (pr == 5 && peek[4] == '{' && len > 0 && len <= MAX_FRAME_BYTES) {
                        uint32_t net_len = 0;
                        if (recv_exact(client_fd, &net_len, sizeof(net_len)) <= 0) {
                            client_running = 0;
                            break;
                        }
                        char *buf = malloc((size_t)len + 1);
                        if (!buf || recv_exact(client_fd, buf, len) <= 0) {
                            free(buf);
                            client_running = 0;
                            break;
                        }
                        buf[len] = '\0';
                        dispatch_lobby_json_frame(db, client_fd, buf, user_id);
                        free(buf);
                    } else {
                        char line[256];
                        ssize_t r = recv(client_fd, line, sizeof(line) - 1, 0);
                        if (r <= 0) {
                            client_running = 0;
                            break;
                        }
                        line[r] = '\0';
                        if (strstr(line, "QUIT") != NULL) state = SRV_STATE_QUIT;
                        else if (strstr(line, "STATE:LOGIN") != NULL) {
                            user_id = -1;
                            state = SRV_STATE_LOGIN;
                        } else if (strstr(line, "STATE:GAME") != NULL) {
                            state = SRV_STATE_GAME;
                        } else if (strstr(line, "STATE:LOBBY") != NULL) {
                            state = SRV_STATE_LOBBY;
                        }
                    }
                    break;
                }

                case SRV_STATE_GAME: {
                    int rc = poll_text_commands(client_fd, &state, &user_id);
                    if (rc <= 0) {
                        client_running = 0;
                    }
                    break;
                }

                case SRV_STATE_QUIT:
                    client_running = 0;
                    break;
            }
        }

        printf("Client deconnecte (user_id=%d)\n", user_id);
        fflush(stdout);
        close(client_fd);
    }

    close(listen_fd);
    sqlite3_close(db);
    return 0;
}