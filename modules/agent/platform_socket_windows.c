#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>

#include "platform.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>

struct Platform_Socket { SOCKET handle; };

static int socket_error(int error) {
    switch (error) {
    case WSAEINTR: return EINTR;
    case WSAEWOULDBLOCK: return EAGAIN;
    case WSAEACCES: return EACCES;
    case WSAEINVAL: return EINVAL;
    case WSAENOBUFS: return ENOMEM;
    case WSAEADDRINUSE: return EADDRINUSE;
    case WSAECONNABORTED: return ECONNABORTED;
    case WSAECONNRESET: return ECONNRESET;
    case WSAESHUTDOWN: case WSAENOTCONN: return EPIPE;
    default: return EIO;
    }
}

static bool socket_startup(void) {
    WSADATA data;
    int error = WSAStartup(MAKEWORD(2, 2), &data);
    if (error) { errno = socket_error(error); return false; }
    if (data.wVersion == MAKEWORD(2, 2)) return true;
    WSACleanup();
    errno = ENOSYS;
    return false;
}

static Platform_Socket *own_socket(SOCKET socket) {
    Platform_Socket *result = malloc(sizeof *result);
    if (result) result->handle = socket;
    return result;
}

static bool socket_nonblocking(SOCKET socket) {
    u_long enabled = 1;
    if (ioctlsocket(socket, FIONBIO, &enabled) == 0) return true;
    errno = socket_error(WSAGetLastError());
    return false;
}

Platform_Socket *platform_listen_loopback(int backlog, unsigned *port) {
    if (!socket_startup()) return NULL;
    SOCKET socket = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, NULL, 0, WSA_FLAG_NO_HANDLE_INHERIT);
    int error;
    if (socket == INVALID_SOCKET) { error = socket_error(WSAGetLastError()); goto failed; }
    BOOL exclusive = TRUE;
    struct sockaddr_in address = {.sin_family = AF_INET};
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int length = sizeof address;
    if (setsockopt(socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&exclusive, sizeof exclusive) == SOCKET_ERROR ||
        bind(socket, (struct sockaddr *)&address, sizeof address) == SOCKET_ERROR ||
        listen(socket, backlog) == SOCKET_ERROR ||
        getsockname(socket, (struct sockaddr *)&address, &length) == SOCKET_ERROR) {
        error = socket_error(WSAGetLastError());
        goto failed;
    }
    if (!socket_nonblocking(socket)) { error = errno; goto failed; }
    Platform_Socket *listener = own_socket(socket);
    if (!listener) { error = errno; goto failed; }
    *port = ntohs(address.sin_port);
    return listener;
failed:
    if (socket != INVALID_SOCKET) closesocket(socket);
    WSACleanup();
    errno = error;
    return NULL;
}

Platform_Socket *platform_socket_accept(Platform_Socket *listener) {
    SOCKET socket = accept(listener->handle, NULL, NULL);
    if (socket == INVALID_SOCKET) { errno = socket_error(WSAGetLastError()); return NULL; }
    int error = 0;
    if (!SetHandleInformation((HANDLE)socket, HANDLE_FLAG_INHERIT, 0)) error = EIO;
    else if (!socket_nonblocking(socket) || !socket_startup()) error = errno;
    else {
        Platform_Socket *client = own_socket(socket);
        if (client) return client;
        error = errno;
        WSACleanup();
    }
    closesocket(socket);
    errno = error;
    return NULL;
}

ptrdiff_t platform_socket_receive(Platform_Socket *socket, void *data, size_t size, bool peek) {
    int count = recv(socket->handle, data, size > INT_MAX ? INT_MAX : (int)size, peek ? MSG_PEEK : 0);
    if (count == SOCKET_ERROR) { errno = socket_error(WSAGetLastError()); return -1; }
    return count;
}

ptrdiff_t platform_socket_send(Platform_Socket *socket, const void *data, size_t size) {
    int count = send(socket->handle, data, size > INT_MAX ? INT_MAX : (int)size, 0);
    if (count == SOCKET_ERROR) { errno = socket_error(WSAGetLastError()); return -1; }
    return count;
}

void platform_socket_close(Platform_Socket *socket) {
    if (!socket) return;
    closesocket(socket->handle);
    WSACleanup();
    free(socket);
}
