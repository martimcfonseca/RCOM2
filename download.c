#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define FTP_CONTROL_PORT 21

int main(int argc, char *argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Uso: %s <hostname>\n", argv[0]);
        exit(-1);
    }

    // Resolver DNS (parte tirada do getip.c que nos davam no exemplo)
    struct hostent *h = gethostbyname(argv[1]);
    if (h == NULL) {
        herror("gethostbyname()");
        exit(-1);
    }

    char *server_ip = inet_ntoa(*((struct in_addr *) h->h_addr_list[0]));
    printf("Host: %s | IP: %s\n", h->h_name, server_ip);

    // Configurar endereco TCP na porta 21 (parte tirada do clientTCP.c do exemplo)
    int sockfd;
    struct sockaddr_in server_addr;
    bzero((char *) &server_addr, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = inet_addr(server_ip);
    server_addr.sin_port = htons(FTP_CONTROL_PORT);

    if ((sockfd = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        perror("socket()");
        exit(-1);
    }

    if (connect(sockfd, (struct sockaddr *) &server_addr, sizeof(server_addr)) < 0) {
        perror("connect()");
        exit(-1);
    }

    // Ler a resposta do servidor
    char buf[1024];
    ssize_t bytes = read(sockfd, buf, sizeof(buf) - 1);
    if (bytes > 0) {
        buf[bytes] = '\0';
        printf("Resposta do servidor:\n%s", buf);
    } else {
        perror("read()");
    }

    close(sockfd);
    return 0;
}