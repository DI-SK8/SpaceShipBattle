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

int main() {
    int s, c, n;
    int clilen;
    struct sockaddr_in srv, cli;
    char buf[512];

#ifdef REUSE
    int optval;
#endif
    char namebuf[128], portbuf[32];

    /* Create socket */
    s = socket(AF_INET, SOCK_STREAM, 0);

#ifdef REUSE
    /* Set option REUSEADDR to allow direct reconnection on socket when client closed */
    optval = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (void *)&optval, sizeof(optval));
#endif

    /* Bind to port, Address = ANY (0.0.0.0) */
    bzero(&srv, sizeof(srv));
    srv.sin_family = AF_INET;
    srv.sin_addr.s_addr = htonl(INADDR_ANY);
    srv.sin_port = htons(6000);
    if (bind(s, (struct sockaddr *) &srv, sizeof(srv)) < 0) {
        perror("error bind");
    }

    /* Max une connection dans la fille d'attente */
    if (listen(s, 2) != 0) {
        perror("error listen");
    }

    printf("Serveur en attente de connexion sur le port 6000...\n");

    /* Accept an incoming connexion. Other side address in cli */
    clilen = sizeof(cli); /* Initial value = size of address buffer */
    c = accept(s, (struct sockaddr *) &cli, &clilen);
    /* And now, clilen holds the size of the filled part of address buffer */

    /* Display incoming address */
    printf("Connexion from %s \n", inet_ntoa(cli.sin_addr));

#ifdef REVDNS // utile si on veut faire un BAN
    getnameinfo((struct sockaddr *) &cli, sizeof(cli),
            namebuf, sizeof(namebuf),
            portbuf, sizeof(portbuf),
            0);
    printf("Hostname : %s\n", namebuf);
#endif

    /* Communication using socket c */
    write(c, "Hello from server\n", 6);

    while(1) {
        bzero(buf, 512);
        n = read(c, buf, 512);

        if (strncmp(buf, "exit", 4) == 0) {
            write(c, "OK\n", 4);
            close(c);
            break;
        }
        char response_msg[1024]; // Un buffer assez grand pour contenir le tout

        // On formate le message proprement : "response from serv : [contenu_du_buf]"
        int len = snprintf(response_msg, sizeof(response_msg), "response from serv %s", buf);

        // On l'envoie au client via la socket
        write(c, response_msg, len);
    }

    close(s);
    return 0;
}