#define REUSE 1
#define REVDNS 0

#include <sys/socket.h>
#include <netinet/in.h>
#include <string.h>
#include <unistd.h>
#include <stdio.h>
#include <arpa/inet.h>
#ifdef REVDNS
#include <netdb.h>
#endif

int main(void) {
    int s, c, n;
    socklen_t clilen;
    struct sockaddr_in srv, cli;
    char buf[512];
    char player_name[64];

#ifdef REUSE
    int optval = 1;
#endif
#if REVDNS
    char namebuf[128], portbuf[32];
#endif

    /* Création de la socket TCP IPv4 */
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) {
        perror("error socket");
        return 1;
    }

#ifdef REUSE
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (void *)&optval, sizeof(optval));
#endif

    memset(&srv, 0, sizeof(srv));
    srv.sin_family = AF_INET;
    srv.sin_addr.s_addr = htonl(INADDR_ANY);
    srv.sin_port = htons(6000);

    if (bind(s, (struct sockaddr *)&srv, sizeof(srv)) < 0) {
        perror("error bind");
        close(s);
        return 1;
    }

    if (listen(s, 2) != 0) {
        perror("error listen");
        close(s);
        return 1;
    }

    /* Boucle principale du serveur : reste actif en permanence */
    while (1) {
        printf("Serveur en attente de connexion sur le port 6000...\n");

        clilen = sizeof(cli);
        c = accept(s, (struct sockaddr *)&cli, &clilen);
        if (c < 0) {
            perror("error accept");
            continue;
        }

        printf("Connexion from %s\n", inet_ntoa(cli.sin_addr));
        player_name[0] = '\0';

#if REVDNS
        getnameinfo((struct sockaddr *)&cli, sizeof(cli),
                    namebuf, sizeof(namebuf),
                    portbuf, sizeof(portbuf),
                    0);
        printf("Hostname : %s\n", namebuf);
#endif

        /* Message d'accueil */
        const char *hello = "Hello from server\n";
        write(c, hello, strlen(hello));

        while (1) {
            memset(buf, 0, sizeof(buf));
            n = read(c, buf, sizeof(buf) - 1);
            if (n <= 0) {
                printf("Client déconnecté.\n");
                break;
            }
            buf[n] = '\0';

            size_t len_in = strlen(buf);
            while (len_in > 0 && (buf[len_in - 1] == '\n' || buf[len_in - 1] == '\r')) {
                buf[--len_in] = '\0';
            }

            if (strcmp(buf, "exit") == 0) {
                const char *ok = "OK\n";
                write(c, ok, strlen(ok));
                break;
            }

            if (strncmp(buf, "PSEUDO:", 6) == 0) {
                const char *pseudo = buf + 6;
                snprintf(player_name, sizeof(player_name), "%s", pseudo);
                printf("pseudo : %s\n", player_name);

                char welcome_user[600];
                int len = snprintf(welcome_user, sizeof(welcome_user), "Bienvenue %s\n", player_name);
                if (len > 0) {
                    write(c, welcome_user, (size_t)len);
                }
                continue;
            }

            if (strncmp(buf, "PASSWORD:", 8) == 0) {
                const char *pseudo = buf + 8;
                snprintf(player_name, sizeof(player_name), "%s", pseudo);
                printf("mot de passe : %s\n", player_name);

                char welcome_user[600];
                int len = snprintf(welcome_user, sizeof(welcome_user), "Bienvenue %s\n", player_name);
                if (len > 0) {
                    write(c, welcome_user, (size_t)len);
                }
                continue;
            }
            const char *reply = NULL;
            if (strcmp(buf, "STATE:LOGIN") == 0) {
                reply = "sur la page de login\n";
            } else if (strcmp(buf, "STATE:LOBBY") == 0) {
                if (player_name[0] != '\0') {
                    char lobby_msg[600];
                    int len = snprintf(lobby_msg, sizeof(lobby_msg), "sur la page du lobby (%s)\n", player_name);
                    if (len > 0) {
                        write(c, lobby_msg, (size_t)len);
                    }
                    continue;
                }
                reply = "sur la page du lobby\n";
            } else if (strcmp(buf, "STATE:GAME") == 0) {
                reply = "sur la page de jeu\n";
            }

            if (reply != NULL) {
                write(c, reply, strlen(reply));
            } else {
                char response_msg[1024];
                int len = snprintf(response_msg, sizeof(response_msg), "response from serv %s\n", buf);
                if (len > 0) {
                    write(c, response_msg, (size_t)len);
                }
            }
        }

        /* On ferme uniquement le client, pas la socket d'écoute s */
        close(c);
    }

    close(s);
    return 0;
}