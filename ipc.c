#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <fcntl.h>
#include <ctype.h>
#include <stdint.h>
#include <sys/socket.h>
#include <pthread.h>
#include <sys/un.h>

static int sfd = -1;

pthread_t ipc_thread;

#define IPC_SOCK_PATH "/tmp/dwl.sock"

int ipc_socket_event_handler(int fd, uint32_t mask, void* data);

void ipc_start() {
    struct sockaddr_un sockaddr;

    sfd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (sfd < 0) {
        fprintf(stderr, "IPC: Failed to open socket\n");
        return;
    }

    sockaddr = (struct sockaddr_un){
        .sun_family = AF_UNIX,
        .sun_path = IPC_SOCK_PATH,
    };

    if (bind(sfd, (struct sockaddr*)&sockaddr, sizeof(sockaddr)) < 0) {
        fprintf(stderr, "IPC: Failed to bind socket\n");
        close(sfd);
        return;
    }

    if (listen(sfd, 50) < 0) {
        fprintf(stderr, "IPC: Failed to listen to socket\n");
        close(sfd);
        unlink(IPC_SOCK_PATH);
        return;
    }

    wl_event_loop_add_fd(event_loop, sfd, WL_EVENT_READABLE, ipc_socket_event_handler, NULL);
}

void ipc_shutdown() {
    close(sfd);
    unlink(IPC_SOCK_PATH);
}

void ipc_monitors(int cfd) {
    struct Monitor* m;
    char output[4096];
    int len = 0;

    len += snprintf(output + len, sizeof(output) - len, "[");
    wl_list_for_each(m, &mons, link) {
        len += snprintf(output + len, sizeof(output) - len, "{\n");
        len += snprintf(output + len, sizeof(output) - len, "\t\"name\": \"%s\",\n", m->wlr_output->name);
        len += snprintf(output + len, sizeof(output) - len, "\t\"seltags\": \"%#010x\"\n", m->tagset[m->seltags]);
        len += snprintf(output + len, sizeof(output) - len, "},\n");
    }
    len -= 2;
    len += snprintf(output + len,
                   sizeof(output) - len, "]\n");
    send(cfd, output, strlen(output), 0);
}

void ipc_clients(int cfd) {
    Client* c;
    char output[4096];
    int len = 0;

    len += snprintf(output + len, sizeof(output) - len, "[");
    wl_list_for_each(c, &clients, link) {
        len += snprintf(output + len, sizeof(output) - len, "{\n");
        len += snprintf(output + len, sizeof(output) - len, "\t\"uid\": %d,\n", c->uid);
        len += snprintf(output + len, sizeof(output) - len, "\t\"class\": \"%s\",\n", client_get_appid(c));
        len += snprintf(output + len, sizeof(output) - len, "\t\"title\": \"%s\",\n", client_get_title(c));
        len += snprintf(output + len, sizeof(output) - len, "\t\"tags\": \"%#010x\",\n", c->tags);
        len += snprintf(output + len, sizeof(output) - len, "\t\"floating\": \"%d\",\n", c->isfloating);
        len += snprintf(output + len, sizeof(output) - len, "\t\"fullscreen\": \"%d\",\n", c->isfullscreen);
        len += snprintf(output + len, sizeof(output) - len, "\t\"monitor\": \"%s\"\n", c->mon->wlr_output->name);
        len += snprintf(output + len, sizeof(output) - len, "},\n");
    }
    len -= 2;
    len += snprintf(output + len, sizeof(output) - len, "]\n");
    send(cfd, output, len, 0);
}

void ipc_focus_client(int cfd, char* input) {
    uint32_t client_uid = 0;
    unsigned long i = 0;
    int start = 0;
    int found = 0;
    Client* c;

    for (; i < strlen(input); i++) {
        if (isspace(input[i])) break;
    }
    if (!strlen(&input[i])) goto error;
    while (isspace(input[i])) i++;
    start = i;
    while (isdigit(input[i])) i++;
    input[i] = 0;
    if (!strlen(&input[start])) goto error;
    client_uid = atoi(&input[start]);
    wl_list_for_each(c, &clients, link) {
        if (c->uid == client_uid) {
            found = 1;
            selmon = c->mon;
            selmon->seltags ^= 1; /* toggle sel tagset */
            if (c->tags & TAGMASK) {
                selmon->tagset[selmon->seltags] = c->tags & TAGMASK;
            }
            focusclient(c, 1);
            arrange(selmon);
        }
    }
    if (!found) goto error;
    return;
error:
    send(cfd, "Not a valid uid\n", sizeof("Not a valid uid\n"), 0);
}

#define CHECK(command) !strncmp(buf, command, MIN(bytes_read, (ssize_t)sizeof(command) - 1))

int ipc_socket_event_handler(int fd, uint32_t mask, void* data) {
    int cfd;
    struct sockaddr_un peer_addr;
    socklen_t peer_addr_size;
    ssize_t bytes_read;
    char buf[1024] = { 0 };
    if (mask & WL_EVENT_READABLE){
        cfd = accept(sfd, (struct sockaddr*)&peer_addr, &peer_addr_size);
        if (cfd < 0) {
            fprintf(stderr, "IPC: Client failed to connect\n");
        }
        fcntl(cfd, F_SETFD, fcntl(cfd, F_GETFD) | FD_CLOEXEC);

        bytes_read = recv(cfd, buf, sizeof(buf), 0);
        if (bytes_read < 1024 - 1) {
            buf[bytes_read] = 0;
        }
        if (CHECK("monitors")) {
            ipc_monitors(cfd);
        }
        else if (CHECK("clients")) {
            ipc_clients(cfd);
        }
        else if (CHECK("focus-client")) {
            ipc_focus_client(cfd, buf);
        }
        else {
            send(cfd, "Unknown command\n", sizeof("Unknown command\n"), 0);
        }
        close(cfd);
    }
    return 0;
}
