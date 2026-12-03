#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define FTP_CONTROL_PORT 21

typedef struct {
    char user[128];
    char password[128];
    char host[256];
    char url_path[512];
    char filename[256];
} ftp_url_t;

int parse_url(const char *raw_url, ftp_url_t *parsed) {
    const char *prefix = "ftp://";
    size_t prefix_len = strlen(prefix);

    if (strncmp(raw_url, prefix, prefix_len) != 0) {
        fprintf(stderr, "Erro: o URL deve comecar por 'ftp://'\n");
        return -1;
    }

    const char *position = raw_url + prefix_len;
    const char *first_slash = strchr(position, '/');
    if (first_slash == NULL || *(first_slash + 1) == '\0') {
        fprintf(stderr, "Erro: falta o caminho do ficheiro (<url-path>) no URL\n");
        return -1;
    }

    // Verificar se existem credenciais (<user>:<password>@) antes da primeira '/' , se não, usamos anonymous
    const char *at_sign = strchr(position, '@');
    const char *host_start = position;

    if (at_sign != NULL && at_sign < first_slash) {
        const char *colon = strchr(position, ':');
        if (colon != NULL && colon < at_sign) {
            size_t user_len = colon - position;
            size_t pass_len = at_sign - (colon + 1);
            if (user_len >= sizeof(parsed->user) || pass_len >= sizeof(parsed->password)) return -1;

            strncpy(parsed->user, position, user_len);
            parsed->user[user_len] = '\0';

            strncpy(parsed->password, colon + 1, pass_len);
            parsed->password[pass_len] = '\0';
        } else {
            size_t user_len = at_sign - position;
            if (user_len >= sizeof(parsed->user)) return -1;

            strncpy(parsed->user, position, user_len);
            parsed->user[user_len] = '\0';
            strcpy(parsed->password, "");
        }
        host_start = at_sign + 1;
    } else {
        strcpy(parsed->user, "anonymous");
        strcpy(parsed->password, "anonymous@");
    }

    // Extrair o host
    size_t host_len = first_slash - host_start;
    if (host_len == 0 || host_len >= sizeof(parsed->host)) {
        fprintf(stderr, "Erro: hostname invalido no URL\n");
        return -1;
    }
    strncpy(parsed->host, host_start, host_len);
    parsed->host[host_len] = '\0';

    // Extrair o url path (sem a '/' inicial)
    const char *path_start = first_slash + 1;
    if (strlen(path_start) >= sizeof(parsed->url_path)) return -1;
    strcpy(parsed->url_path, path_start);

    // Extrair nome do ficheiro local (tudo apos a ultima '/')
    const char *last_slash = strrchr(parsed->url_path, '/');
    const char *fname = (last_slash != NULL) ? (last_slash + 1) : parsed->url_path;
    if (strlen(fname) == 0 || strlen(fname) >= sizeof(parsed->filename)) {
        fprintf(stderr, "Erro: nome de ficheiro invalido no URL\n");
        return -1;
    }
    strcpy(parsed->filename, fname);

    return 0;
}

int save_file(int data_sockfd, const char *filename) {
    FILE *fp = fopen(filename, "wb");
    if (fp == NULL) {
        perror("[Fase: Gravacao] Erro no fopen()");
        return -1;
    }

    char buf[4096];
    ssize_t bytes_read;

    while ((bytes_read = read(data_sockfd, buf, sizeof(buf))) > 0) {
        size_t bytes_written = fwrite(buf, 1, (size_t) bytes_read, fp);
        if (bytes_written < (size_t) bytes_read) {
            perror("[Fase: Gravacao] Erro no fwrite()");
            fclose(fp);
            return -1;
        }
    }

    if (bytes_read < 0) {
        perror("[Fase: Transferencia de Dados] Erro no read()");
        fclose(fp);
        return -1;
    }

    if (fclose(fp) != 0) {
        perror("[Fase: Gravacao] Erro no fclose()");
        return -1;
    }

    return 0;
}

int main(int argc, char *argv[]) {
    if (argc != 2) {
        fprintf(stderr, "Uso: %s ftp://[<user>:<password>@]<host>/<url-path>\n", argv[0]);
        exit(-1);
    }

    ftp_url_t url;
    if (parse_url(argv[1], &url) < 0) {
        exit(-1);
    }

    printf("URL analisado:\n");
    printf("  User     : %s\n", url.user);
    printf("  Password : %s\n", url.password);
    printf("  Host     : %s\n", url.host);
    printf("  Path     : %s\n", url.url_path);
    printf("  Filename : %s\n\n", url.filename);

    // Resolver DNS (parte tirada do getip.c que nos davam no exemplo)
    struct hostent *h = gethostbyname(url.host);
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