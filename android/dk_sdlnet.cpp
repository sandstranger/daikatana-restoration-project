/*
 * dk_sdlnet.cpp -- android/include/SDL3_net/SDL_net.h on BSD sockets (IPv4, non-blocking).
 */
// DK_PLATFORM_IMPLEMENTATION comes from Android.cmake: the compat header is force-included before this line
#include "dk_android_compat.h"

#include <SDL3_net/SDL_net.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>

#include <atomic>

struct NET_Address {
    std::atomic<int> references;
    NET_Status status;
    struct in_addr ip;
    char text[INET_ADDRSTRLEN];
};

struct NET_DatagramSocket {
    int fd;
};

struct NET_StreamSocket {
    int fd;
    NET_Status status;
};

static NET_Address *NewAddress(NET_Status status, struct in_addr ip) {
    auto *address = new NET_Address;
    address->references.store(1);
    address->status = status;
    address->ip = ip;
    address->text[0] = 0;
    if (status == NET_SUCCESS) {
        inet_ntop(AF_INET, &ip, address->text, sizeof(address->text));
    }
    return address;
}

static bool SetNonBlocking(int fd) {
    const int flags = fcntl(fd, F_GETFL, 0);
    return flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

extern "C" {

bool NET_Init(void) {
    return true;
}

void NET_Quit(void) {
}

NET_Address *NET_ResolveHostname(const char *host) {
    if (!host || !*host) {
        SDL_SetError("NET_ResolveHostname: no host");
        return nullptr;
    }
    struct in_addr ip{};
    if (inet_pton(AF_INET, host, &ip) == 1) {
        return NewAddress(NET_SUCCESS, ip);
    }
    struct addrinfo hints{};
    hints.ai_family = AF_INET;
    struct addrinfo *result = nullptr;
    const int error = getaddrinfo(host, nullptr, &hints, &result);
    if (error != 0 || !result) {
        SDL_SetError("Couldn't resolve %s: %s", host, gai_strerror(error));
        // a failed resolve is an address in the failed state, as in SDL3_net
        return NewAddress(NET_FAILURE, ip);
    }
    ip = ((struct sockaddr_in *)result->ai_addr)->sin_addr;
    freeaddrinfo(result);
    return NewAddress(NET_SUCCESS, ip);
}

NET_Status NET_WaitUntilResolved(NET_Address *address, Sint32 timeout) {
    (void)timeout;
    return address ? address->status : NET_FAILURE;
}

NET_Status NET_GetAddressStatus(NET_Address *address) {
    return address ? address->status : NET_FAILURE;
}

const char *NET_GetAddressString(NET_Address *address) {
    return (address && address->status == NET_SUCCESS) ? address->text : nullptr;
}

NET_Address *NET_RefAddress(NET_Address *address) {
    if (address) {
        address->references.fetch_add(1);
    }
    return address;
}

void NET_UnrefAddress(NET_Address *address) {
    if (address && address->references.fetch_sub(1) == 1) {
        delete address;
    }
}

NET_DatagramSocket *NET_CreateDatagramSocket(NET_Address *addr, Uint16 port, SDL_PropertiesID props) {
    const int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        SDL_SetError("socket: %s", strerror(errno));
        return nullptr;
    }
    const int on = 1;
    if (props && SDL_GetBooleanProperty(props, NET_PROP_DATAGRAM_SOCKET_REUSEADDR_BOOLEAN, false)) {
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    }
    if (props && SDL_GetBooleanProperty(props, NET_PROP_DATAGRAM_SOCKET_ALLOW_BROADCAST_BOOLEAN, false)) {
        setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
    }
    if (!SetNonBlocking(fd)) {
        SDL_SetError("fcntl: %s", strerror(errno));
        close(fd);
        return nullptr;
    }
    struct sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    local.sin_addr.s_addr = (addr && addr->status == NET_SUCCESS) ? addr->ip.s_addr : htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&local, sizeof(local)) != 0) {
        SDL_SetError("bind: %s", strerror(errno));
        close(fd);
        return nullptr;
    }
    auto *sock = new NET_DatagramSocket;
    sock->fd = fd;
    return sock;
}

bool NET_SendDatagram(NET_DatagramSocket *sock, NET_Address *address, Uint16 port, const void *buf, int buflen) {
    if (!sock || !address || address->status != NET_SUCCESS || buflen < 0) {
        SDL_SetError("NET_SendDatagram: invalid parameters");
        return false;
    }
    struct sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    to.sin_addr = address->ip;
    const ssize_t sent = sendto(sock->fd, buf, (size_t)buflen, 0, (struct sockaddr *)&to, sizeof(to));
    if (sent < 0) {
        // a full send buffer drops the packet, as UDP would anyway
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return true;
        }
        SDL_SetError("sendto: %s", strerror(errno));
        return false;
    }
    return true;
}

bool NET_ReceiveDatagram(NET_DatagramSocket *sock, NET_Datagram **dgram) {
    if (dgram) {
        *dgram = nullptr;
    }
    if (!sock || !dgram) {
        SDL_SetError("NET_ReceiveDatagram: invalid parameters");
        return false;
    }
    Uint8 buffer[65536];
    struct sockaddr_in from{};
    socklen_t fromLength = sizeof(from);
    const ssize_t received = recvfrom(sock->fd, buffer, sizeof(buffer), 0, (struct sockaddr *)&from, &fromLength);
    if (received < 0) {
        // nothing waiting (or an ICMP error of an earlier send): no datagram, not a failure
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == ECONNREFUSED || errno == EINTR) {
            return true;
        }
        SDL_SetError("recvfrom: %s", strerror(errno));
        return false;
    }
    auto *datagram = (NET_Datagram *)SDL_malloc(sizeof(NET_Datagram) + (size_t)received);
    if (!datagram) {
        return false;
    }
    datagram->addr = NewAddress(NET_SUCCESS, from.sin_addr);
    datagram->port = ntohs(from.sin_port);
    datagram->buf = (Uint8 *)(datagram + 1);
    datagram->buflen = (int)received;
    memcpy(datagram->buf, buffer, (size_t)received);
    *dgram = datagram;
    return true;
}

void NET_DestroyDatagram(NET_Datagram *dgram) {
    if (dgram) {
        NET_UnrefAddress(dgram->addr);
        SDL_free(dgram);
    }
}

void NET_DestroyDatagramSocket(NET_DatagramSocket *sock) {
    if (sock) {
        close(sock->fd);
        delete sock;
    }
}

NET_StreamSocket *NET_CreateClient(NET_Address *address, Uint16 port, SDL_PropertiesID props) {
    (void)props;
    if (!address || address->status != NET_SUCCESS) {
        SDL_SetError("NET_CreateClient: unresolved address");
        return nullptr;
    }
    const int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) {
        SDL_SetError("socket: %s", strerror(errno));
        return nullptr;
    }
    if (!SetNonBlocking(fd)) {
        close(fd);
        return nullptr;
    }
    struct sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    to.sin_addr = address->ip;
    auto *sock = new NET_StreamSocket;
    sock->fd = fd;
    if (connect(fd, (struct sockaddr *)&to, sizeof(to)) == 0) {
        sock->status = NET_SUCCESS;
    } else if (errno == EINPROGRESS) {
        sock->status = NET_WAITING;
    } else {
        SDL_SetError("connect: %s", strerror(errno));
        sock->status = NET_FAILURE;
    }
    return sock;
}

NET_Status NET_WaitUntilConnected(NET_StreamSocket *sock, Sint32 timeout) {
    if (!sock) {
        return NET_FAILURE;
    }
    if (sock->status != NET_WAITING) {
        return sock->status;
    }
    struct pollfd pfd{};
    pfd.fd = sock->fd;
    pfd.events = POLLOUT;
    const int ready = poll(&pfd, 1, timeout < 0 ? -1 : timeout);
    if (ready == 0) {
        return NET_WAITING;
    }
    int error = 0;
    socklen_t length = sizeof(error);
    if (ready < 0 || getsockopt(sock->fd, SOL_SOCKET, SO_ERROR, &error, &length) != 0 || error != 0) {
        SDL_SetError("connect: %s", strerror(error ? error : errno));
        sock->status = NET_FAILURE;
    } else {
        sock->status = NET_SUCCESS;
    }
    return sock->status;
}

bool NET_WriteToStreamSocket(NET_StreamSocket *sock, const void *buf, int buflen) {
    if (!sock || sock->status != NET_SUCCESS || buflen < 0) {
        return false;
    }
    const char *data = (const char *)buf;
    int remaining = buflen;
    while (remaining > 0) {
        const ssize_t sent = send(sock->fd, data, (size_t)remaining, MSG_NOSIGNAL);
        if (sent < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                struct pollfd pfd{};
                pfd.fd = sock->fd;
                pfd.events = POLLOUT;
                poll(&pfd, 1, 1000);
                continue;
            }
            SDL_SetError("send: %s", strerror(errno));
            return false;
        }
        data += sent;
        remaining -= (int)sent;
    }
    return true;
}

int NET_ReadFromStreamSocket(NET_StreamSocket *sock, void *buf, int buflen) {
    if (!sock || sock->status != NET_SUCCESS || buflen < 0) {
        return -1;
    }
    const ssize_t received = recv(sock->fd, buf, (size_t)buflen, 0);
    if (received < 0) {
        return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 0 : -1;
    }
    // the peer closed the connection
    if (received == 0 && buflen > 0) {
        return -1;
    }
    return (int)received;
}

void NET_DestroyStreamSocket(NET_StreamSocket *sock) {
    if (sock) {
        close(sock->fd);
        delete sock;
    }
}

} // extern "C"
