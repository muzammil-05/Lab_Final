#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define STUDENT_ID "533058"
#define BUF_SIZE 8192

static const char *get_content_type(const char *path) {
    size_t len = strlen(path);
    if (len >= 5 && strcmp(path + len - 5, ".html") == 0) {
        return "text/html";
    }
    if (len >= 4 && strcmp(path + len - 4, ".txt") == 0) {
        return "text/plain";
    }
    return "application/octet-stream";
}

static void send_error(int fd, int code, const char *reason, const char *msg) {
    char body[512];
    int body_len = snprintf(body, sizeof(body),
                            "<html><body><h1>%d %s</h1><p>%s</p></body></html>\n",
                            code, reason, msg);

    char header[512];
    int hdr_len = snprintf(header, sizeof(header),
                           "HTTP/1.1 %d %s\r\n"
                           "Content-Type: text/html\r\n"
                           "Content-Length: %d\r\n"
                           "Connection: close\r\n"
                           "X-Student-ID: %s\r\n"
                           "\r\n",
                           code, reason, body_len, STUDENT_ID);

    send(fd, header, (size_t)hdr_len, 0);
    send(fd, body, (size_t)body_len, 0);
}

static void send_file(int fd, const char *filepath, size_t file_size) {
    FILE *fp = fopen(filepath, "rb");
    if (!fp) {
        send_error(fd, 404, "Not Found", "File not found.");
        return;
    }

    const char *ctype = get_content_type(filepath);
    char header[512];
    int hdr_len = snprintf(header, sizeof(header),
                           "HTTP/1.1 200 OK\r\n"
                           "Content-Type: %s\r\n"
                           "Content-Length: %zu\r\n"
                           "Connection: close\r\n"
                           "X-Student-ID: %s\r\n"
                           "\r\n",
                           ctype, file_size, STUDENT_ID);

    send(fd, header, (size_t)hdr_len, 0);

    char chunk[4096];
    size_t nread;
    while ((nread = fread(chunk, 1, sizeof(chunk), fp)) > 0) {
        size_t sent = 0;
        while (sent < nread) {
            ssize_t n = send(fd, chunk + sent, nread - sent, 0);
            if (n <= 0) {
                fclose(fp);
                return;
            }
            sent += (size_t)n;
        }
    }
    fclose(fp);
}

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

    if (listen(srv_fd, 32) < 0) {
        perror("listen");
        close(srv_fd);
        return 1;
    }

    while (1) {
        struct sockaddr_in cli_addr;
        socklen_t cli_len = sizeof(cli_addr);
        int client_fd = accept(srv_fd, (struct sockaddr *)&cli_addr, &cli_len);
        if (client_fd < 0) continue;

        char ip_str[INET_ADDRSTRLEN] = "0.0.0.0";
        inet_ntop(AF_INET, &cli_addr.sin_addr, ip_str, sizeof(ip_str));
        uint16_t cli_port = ntohs(cli_addr.sin_port);

        /* 1. Read until "\r\n\r\n" */
        char req_buf[BUF_SIZE];
        size_t total = 0;
        int found_end = 0;

        while (total < sizeof(req_buf) - 1) {
            ssize_t n = recv(client_fd, req_buf + total, sizeof(req_buf) - 1 - total, 0);
            if (n <= 0) break;
            total += (size_t)n;
            req_buf[total] = '\0';
            if (strstr(req_buf, "\r\n\r\n") != NULL) {
                found_end = 1;
                break;
            }
        }

        if (!found_end || total == 0) {
            close(client_fd);
            continue;
        }

        /* 2. Extract first line (request line) */
        char req_line[1024] = {0};
        char *crlf = strstr(req_buf, "\r\n");
        size_t line_len = crlf ? (size_t)(crlf - req_buf) : strlen(req_buf);
        if (line_len >= sizeof(req_line)) line_len = sizeof(req_line) - 1;
        memcpy(req_line, req_buf, line_len);
        req_line[line_len] = '\0';

        printf("%s:%u %s\n", ip_str, cli_port, req_line);

        /* 3. Split strictly into 3 tokens: method, path, version */
        char method[64] = {0}, path[512] = {0}, version[64] = {0}, extra[64] = {0};
        int parts = sscanf(req_line, "%63s %511s %63s %63s", method, path, version, extra);

        if (parts != 3 || strncmp(version, "HTTP/", 5) != 0) {
            send_error(client_fd, 400, "Bad Request", "Malformed request line.");
            close(client_fd);
            continue;
        }

        if (strcmp(method, "GET") != 0) {
            send_error(client_fd, 501, "Not Implemented", "Only GET is supported.");
            close(client_fd);
            continue;
        }

        /* 4. Map "/" -> "/one.html" and check file */
        const char *effective_path = (strcmp(path, "/") == 0) ? "/one.html" : path;
        if (strstr(effective_path, "..") != NULL) {
            send_error(client_fd, 400, "Bad Request", "Invalid path.");
            close(client_fd);
            continue;
        }

        char full_path[1024];
        size_t root_len = strlen(doc_root);
        if (root_len > 0 && doc_root[root_len - 1] == '/') {
            snprintf(full_path, sizeof(full_path), "%s%s",
                     doc_root, (effective_path[0] == '/') ? effective_path + 1 : effective_path);
        } else {
            snprintf(full_path, sizeof(full_path), "%s%s",
                     doc_root, (effective_path[0] == '/') ? effective_path : "/");
            if (effective_path[0] != '/') {
                snprintf(full_path, sizeof(full_path), "%s/%s", doc_root, effective_path);
            }
        }

        struct stat st;
        if (stat(full_path, &st) != 0 || !S_ISREG(st.st_mode)) {
            send_error(client_fd, 404, "Not Found", "Requested file does not exist.");
            close(client_fd);
            continue;
        }

        send_file(client_fd, full_path, (size_t)st.st_size);
        close(client_fd);
    }

    close(srv_fd);
    return 0;
}
