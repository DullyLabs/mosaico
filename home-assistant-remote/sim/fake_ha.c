#include "fake_ha.h"
#include "../app/home.h"
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

typedef struct { char state[16], mode[16]; int bri, kelvin, hue, sat; } fake_light_t;
static fake_light_t lights[2] = {{"on", "color_temp", 138, 2267, 30, 80}, {"on", "color_temp", 138, 2267, 30, 80}};
static struct { char state[16], fan[8], last_on[16]; int temp; } ac = {"cool", "quiet", "cool", 24};
static time_t timer_end;
int fake_ha_delay_ms, fake_ha_slow_ms, fake_ha_status = 200, fake_ha_silent, fake_ha_shift, fake_ha_refuse, fake_ha_readings;
char fake_ha_calls[4096], fake_ha_batch[2048];

static bool field(const char *body, const char *name, char *value, int size) {
    char key[40];
    snprintf(key, sizeof key, "\"%s\":", name);
    const char *at = strstr(body, key);
    if (!at) return false;
    at += strlen(key);
    int n = *at == '"' ? strcspn(++at, "\"") : *at == '[' ? strcspn(++at, "]") : strcspn(at, ",}");
    snprintf(value, size, "%.*s", n, at);
    return true;
}

// As a line of the template's answer without its first field, e.g. "on|138|color_temp|2267|0|0".
void fake_ha_set(const char *entity, const char *line) {
    if (*entity == 'A') sscanf(line, "%15[^|]|%d|%7[^|]|%15s", ac.state, &ac.temp, ac.fan, ac.last_on);
    else {
        fake_light_t *l = &lights[*entity == 'S'];
        sscanf(line, "%15[^|]|%d|%15[^|]|%d|%d|%d", l->state, &l->bri, l->mode, &l->kelvin, &l->hue, &l->sat);
    }
}

static void light_line(char *text, int size, char name, const fake_light_t *l) {
    bool on = !strcmp(l->state, "on"), white = !strcmp(l->mode, "color_temp");
    // Off, Home Assistant forgets the rest.
    snprintf(text, size, "%c|%s|%d|%s|%d|%d.0|%d.0\n", name, l->state, on ? l->bri : 0, on ? l->mode : "-", on && white ? l->kelvin : 0, on ? l->hue : 0, on ? l->sat : 0);
}

void fake_ha_answer(const char *path, const char *body, char *answer, int size, int *status) {
    char value[64];
    *status = fake_ha_status;
    if (*status != 200) { snprintf(answer, size, "Error"); return; }
    if (!strcmp(path, "/api/events/mosaico_battery")) {
        *status = fake_ha_refuse ? fake_ha_refuse : 200;
        const char *list = strchr(body, '[');
        while (!fake_ha_refuse && list && (list = strchr(list + 1, '['))) fake_ha_readings++;
        snprintf(fake_ha_batch, sizeof fake_ha_batch, "%s\n", body);
        snprintf(answer, size, "{}");
        return;
    }
    if (timer_end && time(NULL) >= timer_end) { timer_end = 0; strcpy(ac.state, "off"); }
    if (!strcmp(path, "/api/template")) {
        char m[64], side[64];
        light_line(m, sizeof m, 'M', &lights[0]);
        light_line(side, sizeof side, 'S', &lights[1]);
        snprintf(answer, size, "%s%sA|%s|%d|%s|%s|22.2\nT|%lld|%lld|3600", m, side, ac.state, ac.temp, ac.fan, ac.last_on, (long long)(timer_end ? timer_end + fake_ha_shift : 0), (long long)time(NULL) + fake_ha_shift);
        return;
    }
    snprintf(answer, size, "[]");
    size_t used = strlen(fake_ha_calls);
    snprintf(fake_ha_calls + used, sizeof fake_ha_calls - used, "%s %s\n", path + 14, body);
    field(body, "entity_id", value, sizeof value);
    if (!strncmp(value, "light.", 6)) {
        fake_light_t *l = &lights[!strcmp(value, SIDE_LIGHT_ID)];
        if (!strcmp(l->state, "unavailable")) return;
        strcpy(l->state, strstr(path, "turn_on") ? "on" : "off");
        if (field(body, "brightness", value, sizeof value)) l->bri = atoi(value);
        if (field(body, "color_temp_kelvin", value, sizeof value)) { l->kelvin = atoi(value); strcpy(l->mode, "color_temp"); }
        if (field(body, "hs_color", value, sizeof value)) { sscanf(value, "%d,%d", &l->hue, &l->sat); strcpy(l->mode, "hs"); }
    } else if (!strncmp(value, "climate.", 8)) {
        if (field(body, "temperature", value, sizeof value)) ac.temp = atoi(value);
        if (field(body, "fan_mode", value, sizeof value)) snprintf(ac.fan, sizeof ac.fan, "%.7s", value);
        if (field(body, "hvac_mode", value, sizeof value)) {
            snprintf(ac.state, sizeof ac.state, "%.15s", value);
            if (strcmp(value, "off")) strcpy(ac.last_on, ac.state);
            if (strcmp(value, "fan_only")) timer_end = strcmp(value, "off") ? timer_end : 0;
        }
    } else if (strstr(path, "timer/start")) {
        int h = 0, m = 0, sec = 0;
        field(body, "duration", value, sizeof value);
        sscanf(value, "%d:%d:%d", &h, &m, &sec);
        timer_end = time(NULL) + h * 3600 + m * 60 + sec;
    } else if (strstr(path, "timer/cancel")) timer_end = 0;
}

static void *serve(void *arg) {
    static pthread_mutex_t one_at_a_time = PTHREAD_MUTEX_INITIALIZER;
    enum { SIZE = 4096 };
    char *request = malloc(SIZE), path[64], answer[300], reply[400];
    int fd = (int)(long)arg, have = 0;
    for (;;) {
        request[have] = 0;
        char *body = strstr(request, "\r\n\r\n"), *length = strcasestr(request, "content-length:");
        int need = body && length ? body + 4 - request + atoi(length + 15) : -1;
        if (need < 0 || have < need) {
            int got = recv(fd, request + have, SIZE - 1 - have, 0);
            if (got <= 0) break;
            have += got;
            continue;
        }
        char after = request[need];
        request[need] = 0;
        sscanf(request, "POST %63s", path);
        if (fake_ha_delay_ms) usleep(fake_ha_delay_ms * 1000);
        if (fake_ha_silent) break;
        int status;
        pthread_mutex_lock(&one_at_a_time);
        fake_ha_answer(path, body + 4, answer, sizeof answer, &status);
        pthread_mutex_unlock(&one_at_a_time);
        if (fake_ha_slow_ms && strstr(body, SIDE_LIGHT_ID) && strstr(path, "/light/")) usleep(fake_ha_slow_ms * 1000);
        int n = snprintf(reply, sizeof reply, "HTTP/1.1 %d X\r\nContent-Type: text/plain\r\nContent-Length: %d\r\n\r\n%s", status, (int)strlen(answer), answer);
        send(fd, reply, n, 0);
        request[need] = after;
        memmove(request, request + need, have -= need);
    }
    close(fd);
    free(request);
    return NULL;
}

static void *welcome(void *server) {
    pthread_t thread;
    for (int fd; (fd = accept((int)(long)server, NULL, NULL)) >= 0;) if (!pthread_create(&thread, NULL, serve, (void *)(long)fd)) pthread_detach(thread);
    return NULL;
}

int fake_ha_start(int port) {
    int server = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (bind(server, (struct sockaddr *)&address, sizeof address) || listen(server, 4)) { perror("fake_ha"); exit(1); }
    pthread_t thread;
    pthread_create(&thread, NULL, welcome, (void *)(long)server);
    getsockname(server, (struct sockaddr *)&address, &(socklen_t){sizeof address});
    return ntohs(address.sin_port);
}
