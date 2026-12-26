// Just enough HTTP/1.1 over one kept-alive connection to talk to Home Assistant on the home network.
#include "home.h"
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

enum { CONNECT_MS = 3000, ANSWER_MS = 8000 };
static int fd = -1;
static char head[1024];

void http_close(void) {
    if (fd >= 0) close(fd);
    fd = -1;
}

static bool dial(const ha_config_t *config) {
    char port[8];
    snprintf(port, sizeof port, "%d", config->port);
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *address;
    if (getaddrinfo(config->host, port, &hints, &address)) return false;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1, error = 0;
    socklen_t length = sizeof error;
    fcntl(fd, F_SETFL, O_NONBLOCK);
    bool ok = !connect(fd, address->ai_addr, address->ai_addrlen) ||
        (errno == EINPROGRESS && poll(&(struct pollfd){.fd = fd, .events = POLLOUT}, 1, CONNECT_MS) == 1 &&
         !getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) && !error);
    freeaddrinfo(address);
    if (!ok) { http_close(); return false; }
    fcntl(fd, F_SETFL, 0);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &(struct timeval){.tv_sec = ANSWER_MS / 1000}, sizeof(struct timeval));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &(struct timeval){.tv_sec = CONNECT_MS / 1000}, sizeof(struct timeval));
    return true;
}

static bool send_all(const char *data, int length) {
    for (int sent; length > 0; data += sent, length -= sent) if ((sent = send(fd, data, length, 0)) <= 0) return false;
    return true;
}

// Reads one answer, keeping the first `size` - 1 bytes of its body. 0 when the connection closed before any of it.
static int receive(char *answer, int size) {
    int length = 0;
    char *body = NULL;
    while (!body) {
        int got = length < (int)sizeof head - 1 ? recv(fd, head + length, sizeof head - 1 - length, 0) : -1;
        if (got <= 0) return length || got < 0 ? NO_ANSWER : 0;
        head[length += got] = 0;
        body = strstr(head, "\r\n\r\n");
    }
    *body = 0;
    body += 4;
    int status = !strncmp(head, "HTTP/1.", 7) && head[7] >= '0' && head[7] <= '9' && head[8] == ' ' ? atoi(head + 9) : 0;
    int left = -1, kept = 0, have = head + length - body;
    bool keep = true;
    for (char *line = strstr(head, "\r\n"); line; line = strstr(line + 2, "\r\n")) {
        if (!strncasecmp(line + 2, "Content-Length:", 15)) left = atoi(line + 17);
        if (!strncasecmp(line + 2, "Connection: close", 17)) keep = false;
    }
    if (left < 0) return NO_ANSWER;
    for (char *from = body;; from = head) {
        if (have > left) have = left;
        int copy = have < size - 1 - kept ? have : size - 1 - kept;
        memcpy(answer + kept, from, copy);
        kept += copy;
        left -= have;
        if (!left) break;
        if ((have = recv(fd, head, sizeof head, 0)) <= 0) return NO_ANSWER;
    }
    answer[kept] = 0;
    if (!keep) http_close();
    return status ? status : NO_ANSWER;
}

int http_post(const ha_config_t *config, const char *path, const char *body, char *answer, int size) {
    int length = strlen(body);
    // A kept connection may have closed since: then nothing was handled, and a new one gets the request.
    for (bool kept = fd >= 0;; kept = false) {
        if (!kept && !dial(config)) return NOT_CONNECTED;
        int n = snprintf(head, sizeof head, "POST %s HTTP/1.1\r\nHost: %s:%d\r\nAuthorization: Bearer %s\r\nContent-Type: application/json\r\nContent-Length: %d\r\n\r\n",
                         path, config->host, config->port, config->token, length);
        if (n >= (int)sizeof head) return NOT_CONNECTED;
        int status = send_all(head, n) && send_all(body, length) ? receive(answer, size) : 0;
        if (status > 0) return status;
        http_close();
        if (status < 0 || !kept) return NO_ANSWER;
    }
}
