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

enum { CONNECT_MS = 3000, LOOK_MS = 100 };

void http_close(http_t *h) {
    if (h->fd >= 0) close(h->fd);
    h->fd = -1;
}

static bool dial(http_t *h, const ha_config_t *config) {
    char port[8];
    snprintf(port, sizeof port, "%d", config->port);
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *address;
    if (getaddrinfo(config->host, port, &hints, &address)) return false;
    int fd = h->fd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1, error = 0;
    socklen_t length = sizeof error;
    fcntl(fd, F_SETFL, O_NONBLOCK);
    bool ok = !connect(fd, address->ai_addr, address->ai_addrlen) ||
        (errno == EINPROGRESS && poll(&(struct pollfd){.fd = fd, .events = POLLOUT}, 1, CONNECT_MS) == 1 &&
         !getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) && !error);
    freeaddrinfo(address);
    if (!ok) { http_close(h); return false; }
    fcntl(fd, F_SETFL, 0);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &(struct timeval){.tv_sec = CONNECT_MS / 1000}, sizeof(struct timeval));
    return true;
}

static bool send_all(int fd, const char *data, int length) {
    for (int sent; length > 0; data += sent, length -= sent) if ((sent = send(fd, data, length, 0)) <= 0) return false;
    return true;
}

// As `recv`, for up to `*left_ms`. HUNG_UP as soon as `enough` says so.
static int hear(int fd, char *data, int size, bool (*enough)(int lane), int lane, int *left_ms) {
    for (; *left_ms > 0; *left_ms -= LOOK_MS) {
        if (enough(lane)) return HUNG_UP;
        if (poll(&(struct pollfd){.fd = fd, .events = POLLIN}, 1, LOOK_MS)) return recv(fd, data, size, 0);
    }
    return NO_ANSWER;
}

// Reads one answer, keeping the first `size` - 1 bytes of its body. 0 when the connection closed before any of it.
static int receive(http_t *h, bool (*enough)(int lane), int lane, int left_ms, char *answer, int size) {
    char *head = h->head;
    int length = 0;
    char *body = NULL;
    while (!body) {
        int got = length < (int)sizeof h->head - 1 ? hear(h->fd, head + length, sizeof h->head - 1 - length, enough, lane, &left_ms) : NO_ANSWER;
        if (got <= 0) return got == HUNG_UP ? HUNG_UP : length || got < 0 ? NO_ANSWER : 0;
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
        if ((have = hear(h->fd, head, sizeof h->head, enough, lane, &left_ms)) <= 0) return have == HUNG_UP ? HUNG_UP : NO_ANSWER;
    }
    answer[kept] = 0;
    if (!keep) http_close(h);
    return status ? status : NO_ANSWER;
}

int http_post(http_t *h, const ha_config_t *config, bool (*enough)(int lane), int lane, int answer_ms, const char *path, const char *body, char *answer, int size) {
    int length = strlen(body);
    // A kept connection may have closed since: then nothing was handled, and a new one gets the request.
    for (bool kept = h->fd >= 0;; kept = false) {
        if (!kept && !dial(h, config)) return NOT_CONNECTED;
        int n = snprintf(h->head, sizeof h->head, "POST %s HTTP/1.1\r\nHost: %s:%d\r\nAuthorization: Bearer %s\r\nContent-Type: application/json\r\nContent-Length: %d\r\n\r\n",
                         path, config->host, config->port, config->token, length);
        if (n >= (int)sizeof h->head) return NOT_CONNECTED;
        int status = send_all(h->fd, h->head, n) && send_all(h->fd, body, length) ? receive(h, enough, lane, answer_ms, answer, size) : 0;
        if (status > 0) return status;
        http_close(h);
        if (status < 0 || !kept) return status < 0 ? status : NO_ANSWER;
    }
}
