#define _POSIX_C_SOURCE 200112L

#include "config/config.h"
#include "db_auth.h"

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

    json_extract_string(payload, "type", type, sizeof(type));

    if (strcmp(type, "AUTH_REQ") != 0 ||
        !json_extract_string(payload, "username", username, sizeof(username)) ||
        !json_extract_string(payload, "password", password, sizeof(password))) {
        send_frame(client_fd, "{\"type\":\"AUTH_RESP\",\"status\":\"AUTH_ERR_BAD_INPUT\",\"user_id\":-1}");
        return;
    }

    int user_id = -1;
    auth_status_t st = db_auth_login_or_register(db, username, password, &user_id);

    char resp[256];
    snprintf(resp, sizeof(resp),
             "{\"type\":\"AUTH_RESP\",\"status\":\"%s\",\"user_id\":%d}",
             auth_status_name(st), user_id);
    send_frame(client_fd, resp);

    if (st == AUTH_OK_LOGIN || st == AUTH_OK_CREATED) {
        *user_id_out = user_id;
        *state = SRV_STATE_LOBBY;
    }
}

static int poll_text_commands(int client_fd, server_state_t *state) {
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
    if (strstr(line, "STATE:GAME") != NULL) {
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

    int listen_fd = create_listen_socket(SERVER_HOST, (uint16_t)SERVER_PORT);
    if (listen_fd < 0) {
        sqlite3_close(db);
        return 1;
    }

    printf("Serveur en ecoute sur %s:%d (DB: %s)\n", SERVER_HOST, SERVER_PORT, DB_PATH);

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

                case SRV_STATE_LOBBY:
                case SRV_STATE_GAME: {
                    int rc = poll_text_commands(client_fd, &state);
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
        close(client_fd);
    }

    close(listen_fd);
    sqlite3_close(db);
    return 0;
}