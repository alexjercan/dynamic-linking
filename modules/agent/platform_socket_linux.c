#define _GNU_SOURCE
#include "platform.h"

#include <errno.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

struct Platform_Socket { int fd; };

static Platform_Socket *own_socket(int fd) {
    if (fd < 0) return NULL;
    Platform_Socket *result = malloc(sizeof *result);
    if (!result) {
        int error = errno;
        close(fd);
        errno = error;
        return NULL;
    }
    result->fd = fd;
    return result;
}

Platform_Socket *platform_listen_loopback(int backlog, unsigned *port) {
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return NULL;
    struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    socklen_t len = sizeof address;
    if (bind(fd, (struct sockaddr *)&address, sizeof address) < 0 || listen(fd, backlog) < 0 ||
        getsockname(fd, (struct sockaddr *)&address, &len) < 0) {
        int error = errno;
        close(fd);
        errno = error;
        return NULL;
    }
    *port = ntohs(address.sin_port);
    return own_socket(fd);
}

Platform_Socket *platform_socket_accept(Platform_Socket *listener) {
    return own_socket(accept4(listener->fd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC));
}

ptrdiff_t platform_socket_receive(Platform_Socket *socket, void *data, size_t size, bool peek) {
    return recv(socket->fd, data, size, peek ? MSG_PEEK : 0);
}

ptrdiff_t platform_socket_send(Platform_Socket *socket, const void *data, size_t size) {
    return send(socket->fd, data, size, MSG_NOSIGNAL);
}

void platform_socket_close(Platform_Socket *socket) {
    if (!socket) return;
    close(socket->fd);
    free(socket);
}
