#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <ctype.h>

#define FTP_CONTROL_PORT 21
#define FTP_RESP_MAX 4096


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
    const char *at_sign = NULL;
    for (const char *p = position; p < first_slash; p++) {
        if (*p == '@') at_sign = p;
    }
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

int read_ftp_response(int sockfd, char *resp, size_t resp_size) {
    char acc[FTP_RESP_MAX];     /* acumula tudo o que foi lido */
    size_t acc_len = 0;
    size_t line_start = 0;      /* inicio da linha ainda nao processada */

    while (1) {
        /* Processar todas as linhas completas (terminadas em \r\n) no acumulador */
        while (1) {
            char *eol = NULL;
            for (size_t i = line_start; i + 1 < acc_len; i++) {
                if (acc[i] == '\r' && acc[i + 1] == '\n') {
                    eol = &acc[i];
                    break;
                }
            }
            if (eol == NULL) break;     /* linha incompleta: ler mais dados */

            size_t line_len = (size_t)(eol - &acc[line_start]);
            const char *line = &acc[line_start];

            /* Linha terminal: 3 digitos seguidos de espaco */
            if (line_len >= 4 &&
                isdigit((unsigned char) line[0]) &&
                isdigit((unsigned char) line[1]) &&
                isdigit((unsigned char) line[2]) &&
                line[3] == ' ') {

                int code = (line[0] - '0') * 100 +
                           (line[1] - '0') * 10 +
                           (line[2] - '0');

                if (resp != NULL && resp_size > 0) {
                    size_t total = (size_t)(eol - acc) + 2;   /* inclui \r\n */
                    size_t n = (total < resp_size - 1) ? total : resp_size - 1;
                    memcpy(resp, acc, n);
                    resp[n] = '\0';
                }
                return code;
            }

            /* Linha intermedia (NNN-...) ou continuacao: avancar */
            line_start = (size_t)(eol - acc) + 2;
        }

        if (acc_len >= sizeof(acc) - 1) {
            fprintf(stderr, "Erro: resposta FTP demasiado grande\n");
            return -1;
        }

        ssize_t n = read(sockfd, acc + acc_len, sizeof(acc) - 1 - acc_len);
        if (n < 0) {
            perror("[Fase: Controlo] Erro no read()");
            return -1;
        }
        if (n == 0) {
            fprintf(stderr, "Erro: ligacao fechada pelo servidor\n");
            return -1;
        }
        acc_len += (size_t) n;
    }
}

/* Envia todos os bytes (o write() pode escrever menos do que o pedido) */
static int send_all(int sockfd, const char *data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(sockfd, data + sent, len - sent);
        if (n < 0) {
            perror("[Fase: Controlo] Erro no write()");
            return -1;
        }
        sent += (size_t) n;
    }
    return 0;
}

/*
 * Envia "<cmd> <arg>\r\n" (ou "<cmd>\r\n" se arg == NULL), le a resposta
 * e valida o codigo. Devolve o codigo recebido, ou -1 em caso de erro.
 * Se o codigo recebido != expected, escreve erro e devolve -1.
 */
int ftp_command(int sockfd, const char *cmd, const char *arg,
                int expected, char *resp, size_t resp_size) {
    char line[512];
    int len;

    if (arg != NULL)
        len = snprintf(line, sizeof(line), "%s %s\r\n", cmd, arg);
    else
        len = snprintf(line, sizeof(line), "%s\r\n", cmd);

    if (len < 0 || (size_t) len >= sizeof(line)) {
        fprintf(stderr, "Erro: comando %s demasiado grande\n", cmd);
        return -1;
    }

    if (send_all(sockfd, line, (size_t) len) < 0) return -1;

    int code = read_ftp_response(sockfd, resp, resp_size);
    if (code < 0) return -1;

    if (code != expected) {
        fprintf(stderr, "Erro: %s -> esperado %d, recebido %d\n%s",
                cmd, expected, code, resp);
        return -1;
    }
    return code;
}

/* Autenticacao + modo binario */
int ftp_login(int sockfd, const ftp_url_t *url) {
    char resp[FTP_RESP_MAX];
    char line[512];
    int code;

    /* USER -> 331 (precisa de password) */
    int len = snprintf(line, sizeof(line), "USER %s\r\n", url->user);
    if (len < 0 || (size_t) len >= sizeof(line)) return -1;
    if (send_all(sockfd, line, (size_t) len) < 0) return -1;
    code = read_ftp_response(sockfd, resp, sizeof(resp));
    if (code < 0) return -1;
    printf("USER -> %s", resp);

    if (code == 331) {
        /* PASS -> 230 (login efetuado) */
        if (ftp_command(sockfd, "PASS", url->password, 230,
                        resp, sizeof(resp)) < 0) return -1;
        printf("PASS -> %s", resp);
    } else if (code != 230) {
        /* 230 logo apos USER = servidor nao pede password; senao e erro */
        fprintf(stderr, "Erro: USER -> esperado 331, recebido %d\n%s", code, resp);
        return -1;
    }

    /* TYPE I -> 200 (modo binario) */
    if (ftp_command(sockfd, "TYPE", "I", 200, resp, sizeof(resp)) < 0) return -1;
    printf("TYPE I -> %s", resp);

    return 0;
}

int parse_pasv_response(const char *resp, char *ip, size_t ip_size, int *port) {
    const char *start = strchr(resp, '(');
    if (start == NULL) {
        fprintf(stderr, "Erro: resposta PASV sem '('\n");
        return -1;
    }

    int h1, h2, h3, h4, p1, p2;
    if (sscanf(start, "(%d,%d,%d,%d,%d,%d)", &h1, &h2, &h3, &h4, &p1, &p2) != 6) {
        fprintf(stderr, "Erro: resposta PASV mal formada\n");
        return -1;
    }

    int values[6] = {h1, h2, h3, h4, p1, p2};
    for (int i = 0; i < 6; i++) {
        if (values[i] < 0 || values[i] > 255) {
            fprintf(stderr, "Erro: valor invalido na resposta PASV\n");
            return -1;
        }
    }

    int n = snprintf(ip, ip_size, "%d.%d.%d.%d", h1, h2, h3, h4);
    if (n < 0 || (size_t) n >= ip_size) return -1;

    *port = p1 * 256 + p2;

    return 0;
}

int ftp_passive(int sockfd, char* ip, size_t ip_size, int* port){
    char resp[FTP_RESP_MAX];
    // char line[] = "PASV"; Comentei estas variaveis porque nao estavam a ser usadas e davam erro a compilar
    // int code;

    if (ftp_command(sockfd, "PASV", NULL, 227, resp, sizeof(resp)) < 0) return -1;

    return parse_pasv_response(resp, ip, ip_size, port);
}


// Pede o ficheiro, grava-o localmente e valida o fim da transferencia
int ftp_retr(int sockfd, int data_sockfd, const ftp_url_t *url) {
    char resp[FTP_RESP_MAX];
    char line[600];

    // Enviar RETR <url_path> e validar o codigo 150 ou o codigo 125
    int len = snprintf(line, sizeof(line), "RETR %s\r\n", url->url_path);
    if (len < 0 || (size_t) len >= sizeof(line)) {
        fprintf(stderr, "Erro [Fase: Pedido RETR]: caminho do ficheiro demasiado grande\n");
        close(data_sockfd);
        return -1;
    }
    if (send_all(sockfd, line, (size_t) len) < 0) {
        close(data_sockfd);
        return -1;
    }

    int code = read_ftp_response(sockfd, resp, sizeof(resp));
    if (code < 0) {
        fprintf(stderr, "Erro [Fase: Pedido RETR]: falha ao ler resposta do servidor\n");
        close(data_sockfd);
        return -1;
    }
    if (code != 150 && code != 125) {
        fprintf(stderr, "Erro [Fase: Pedido RETR]: esperado 150 ou 125, recebido %d\n%s", code, resp);
        close(data_sockfd);
        return -1;
    }
    printf("RETR -> %s", resp);

    // Ler dados do socket de dados e gravar no ficheiro local
    printf("A descarregar '%s'...\n", url->filename);
    if (save_file(data_sockfd, url->filename) < 0) {
        fprintf(stderr, "Erro [Fase: Transferencia/Gravacao]: falha ao guardar '%s'\n", url->filename);
        close(data_sockfd);
        return -1;
    }

    // Fechar canal de dados e confirmar que se recebeu uma resposta com o codigo 226
    close(data_sockfd);

    code = read_ftp_response(sockfd, resp, sizeof(resp));
    if (code < 0) {
        fprintf(stderr, "Erro [Fase: Confirmacao de Transferencia]: falha ao ler resposta final\n");
        return -1;
    }
    if (code != 226) {
        fprintf(stderr, "Erro [Fase: Confirmacao de Transferencia]: esperado 226, recebido %d\n%s", code, resp);
        return -1;
    }
    printf("Transferencia -> %s", resp);

    return 0;
}

// Encerra a sessao FTP e fecha o socket de controlo
int ftp_quit(int sockfd) {
    char resp[FTP_RESP_MAX];

    if (ftp_command(sockfd, "QUIT", NULL, 221, resp, sizeof(resp)) < 0) {
        fprintf(stderr, "Erro [Fase: Termino de Sessao]: falha ao encerrar ligacao FTP\n");
        close(sockfd);
        return -1;
    }
    printf("QUIT -> %s", resp);

    close(sockfd);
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
    char resp[FTP_RESP_MAX];
    int code = read_ftp_response(sockfd, resp, sizeof(resp));
    if (code < 0) {
        close(sockfd);
        exit(-1);
    }
    printf("Resposta do servidor:\n%s", resp);
    if (code != 220) {
        fprintf(stderr, "Erro: esperado 220, recebido %d\n", code);
        close(sockfd);
        exit(-1);
    }

    if (ftp_login(sockfd, &url) < 0) {
        close(sockfd);
        exit(-1);
    }

    char data_ip[16];
    int data_port;
    if (ftp_passive(sockfd,data_ip, sizeof(data_ip),&data_port) < 0) {
        close(sockfd);
        exit(-1);
    }
    printf("Data: %s:%d\n", data_ip, data_port);

    int data_sockfd;
    struct sockaddr_in data_server_addr;
    bzero((char *) &data_server_addr, sizeof(data_server_addr));
    data_server_addr.sin_family = AF_INET;
    data_server_addr.sin_addr.s_addr = inet_addr(data_ip);
    data_server_addr.sin_port = htons(data_port);

    if ((data_sockfd = socket(AF_INET, SOCK_STREAM, 0)) < 0) {
        perror("socket()");
        close(sockfd);
        exit(-1);
    }

    if (connect(data_sockfd, (struct sockaddr *) &data_server_addr, sizeof(data_server_addr)) < 0) {
        perror("connect()");
        close(data_sockfd);
        close(sockfd);
        exit(-1);
    }

    // Descarregar o ficheiro
    if (ftp_retr(sockfd, data_sockfd, &url) < 0) {
        close(sockfd);
        exit(-1);
    }

    // Encerrar a sessao FTP
    if (ftp_quit(sockfd) < 0) {
        exit(-1);
    }

    printf("Sucesso: o ficheiro '%s' foi guardado na diretoria atual.\n", url.filename);
    return 0;
}