#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int main(int argc, char *argv[]) {
    int port = (argc >= 2) ? atoi(argv[1]) : 43058;
    const char *doc_root = (argc >= 3) ? argv[2] : "./my_web";

    int srv_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (srv_fd < 0) {
        perror("socket");
        return 1;
    }

    int opt = 1;
    setsockopt(srv_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);

    if (bind(srv_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(srv_fd);
        return 1;
    }

    if (listen(srv_fd, 16) < 0) {
        perror("listen");
        close(srv_fd);
        return 1;
    }

    printf("Simple C server running on port %d...\n", port);

    while (1) {
        int client_fd = accept(srv_fd, NULL, NULL);
        if (client_fd < 0) continue;

        char buf[4096];
        memset(buf, 0, sizeof(buf));
        recv(client_fd, buf, sizeof(buf) - 1, 0);
        printf("--- Request ---\n%s\n", buf);

        char filepath[512];
        snprintf(filepath, sizeof(filepath), "%s/one.html", doc_root);

        FILE *fp = fopen(filepath, "rb");
        if (!fp) {
            const char *not_found =
                "HTTP/1.1 404 Not Found\r\n"
                "Content-Type: text/html\r\n"
                "Content-Length: 13\r\n"
                "Connection: close\r\n"
                "X-Student-ID: 533058\r\n"
                "\r\n"
                "404 Not Found";
            send(client_fd, not_found, strlen(not_found), 0);
            close(client_fd);
            continue;
        }

        fseek(fp, 0, SEEK_END);
        long file_size = ftell(fp);
        rewind(fp);

        char *body = malloc((size_t)file_size + 1);
        size_t nread = fread(body, 1, (size_t)file_size, fp);
        body[nread] = '\0';
        fclose(fp);

        char header[512];
        snprintf(header, sizeof(header),
                 "HTTP/1.1 200 OK\r\n"
                 "Content-Type: text/html\r\n"
                 "Content-Length: %zu\r\n"
                 "Connection: close\r\n"
                 "X-Student-ID: 533058\r\n"
                 "\r\n",
                 nread);

        send(client_fd, header, strlen(header), 0);
        send(client_fd, body, nread, 0);

        free(body);
        close(client_fd);
    }

    close(srv_fd);
    return 0;
}