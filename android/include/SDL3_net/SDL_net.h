/*
 * SDL3_net/SDL_net.h on Android: the part of the SDL3_net API that Daikatana uses (qcommon/net_sdl3.cpp,
 * user/udpclient.cpp, the GameSpy code), on BSD sockets (android/dk_sdlnet.cpp, libdk_platform.so).
 * IPv4 only, like the game's netadr_t. Same semantics as SDL3_net: resolving runs synchronously, so an address
 * is resolved (or failed) when NET_ResolveHostname returns; sockets are non-blocking.
 */
#ifndef DK_ANDROID_SDL_NET_H
#define DK_ANDROID_SDL_NET_H

#include <SDL3/SDL.h>

#define SDL_NET_MAJOR_VERSION 3
#define SDL_NET_MINOR_VERSION 0
#define SDL_NET_MICRO_VERSION 0

#ifdef __cplusplus
extern "C" {
#endif

typedef enum NET_Status
{
    NET_FAILURE = -1,
    NET_WAITING = 0,
    NET_SUCCESS = 1
} NET_Status;

typedef struct NET_Address NET_Address;
typedef struct NET_DatagramSocket NET_DatagramSocket;
typedef struct NET_StreamSocket NET_StreamSocket;

typedef struct NET_Datagram
{
    NET_Address *addr;
    Uint16 port;
    Uint8 *buf;
    int buflen;
} NET_Datagram;

/* properties of NET_CreateDatagramSocket */
#define NET_PROP_DATAGRAM_SOCKET_ALLOW_BROADCAST_BOOLEAN "SDL_net.datagram.allow_broadcast"
#define NET_PROP_DATAGRAM_SOCKET_REUSEADDR_BOOLEAN "SDL_net.datagram.reuseaddr"

__attribute__((visibility("default"))) bool NET_Init(void);
__attribute__((visibility("default"))) void NET_Quit(void);

__attribute__((visibility("default"))) NET_Address *NET_ResolveHostname(const char *host);
__attribute__((visibility("default"))) NET_Status NET_WaitUntilResolved(NET_Address *address, Sint32 timeout);
__attribute__((visibility("default"))) NET_Status NET_GetAddressStatus(NET_Address *address);
__attribute__((visibility("default"))) const char *NET_GetAddressString(NET_Address *address);
__attribute__((visibility("default"))) NET_Address *NET_RefAddress(NET_Address *address);
__attribute__((visibility("default"))) void NET_UnrefAddress(NET_Address *address);

__attribute__((visibility("default"))) NET_DatagramSocket *NET_CreateDatagramSocket(NET_Address *addr, Uint16 port,
                                                                                    SDL_PropertiesID props);
__attribute__((visibility("default"))) bool NET_SendDatagram(NET_DatagramSocket *sock, NET_Address *address,
                                                             Uint16 port, const void *buf, int buflen);
__attribute__((visibility("default"))) bool NET_ReceiveDatagram(NET_DatagramSocket *sock, NET_Datagram **dgram);
__attribute__((visibility("default"))) void NET_DestroyDatagram(NET_Datagram *dgram);
__attribute__((visibility("default"))) void NET_DestroyDatagramSocket(NET_DatagramSocket *sock);

__attribute__((visibility("default"))) NET_StreamSocket *NET_CreateClient(NET_Address *address, Uint16 port,
                                                                          SDL_PropertiesID props);
__attribute__((visibility("default"))) NET_Status NET_WaitUntilConnected(NET_StreamSocket *sock, Sint32 timeout);
__attribute__((visibility("default"))) bool NET_WriteToStreamSocket(NET_StreamSocket *sock, const void *buf, int buflen);
__attribute__((visibility("default"))) int NET_ReadFromStreamSocket(NET_StreamSocket *sock, void *buf, int buflen);
__attribute__((visibility("default"))) void NET_DestroyStreamSocket(NET_StreamSocket *sock);

#ifdef __cplusplus
}
#endif

#endif /* DK_ANDROID_SDL_NET_H */
