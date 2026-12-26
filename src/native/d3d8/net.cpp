// Network play (direct IP / LAN, no servers).
//
// STEELBLADES_NET_LOOPBACK=1 (set for every test run): sockets the game binds to all interfaces are
// bound to 127.0.0.1 instead. A test on one PC then never opens a port to the network, and Windows
// shows no firewall prompt on the player's desktop. bind, connect and listen are logged.
#include <winsock2.h>  // before windows.h (pulled in by d3d8impl.h)
#include "d3d8impl.h"

namespace {
using BindFn = int(WSAAPI*)(SOCKET, const sockaddr*, int);
using ConnectFn = int(WSAAPI*)(SOCKET, const sockaddr*, int);
using ListenFn = int(WSAAPI*)(SOCKET, int);
BindFn g_bind;
ConnectFn g_connect;
ListenFn g_listen;
bool g_loopback;

void Describe(const sockaddr* a, char* out, size_t size)
{
    if (a && a->sa_family == AF_INET)
    {
        const auto* in = reinterpret_cast<const sockaddr_in*>(a);
        const BYTE* ip = reinterpret_cast<const BYTE*>(&in->sin_addr);
        sprintf_s(out, size, "%u.%u.%u.%u:%u", ip[0], ip[1], ip[2], ip[3], ntohs(in->sin_port));
    }
    else
        strcpy_s(out, size, "(not IPv4)");
}

int WSAAPI HookBind(SOCKET s, const sockaddr* a, int len)
{
    sockaddr_in local;
    if (g_loopback && a && a->sa_family == AF_INET && len >= static_cast<int>(sizeof local) &&
        reinterpret_cast<const sockaddr_in*>(a)->sin_addr.s_addr == htonl(INADDR_ANY))
    {
        local = *reinterpret_cast<const sockaddr_in*>(a);
        local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a = reinterpret_cast<const sockaddr*>(&local);
    }
    int r = g_bind(s, a, len);
    char text[64];
    Describe(a, text, sizeof text);
    Log("net: bind %s -> %d (%d)", text, r, r ? WSAGetLastError() : 0);
    return r;
}

int WSAAPI HookConnect(SOCKET s, const sockaddr* a, int len)
{
    int r = g_connect(s, a, len);
    char text[64];
    Describe(a, text, sizeof text);
    Log("net: connect %s -> %d (%d)", text, r, r ? WSAGetLastError() : 0);
    return r;
}

int WSAAPI HookListen(SOCKET s, int backlog)
{
    int r = g_listen(s, backlog);
    Log("net: listen -> %d", r);
    return r;
}
}  // namespace

void InstallNet()
{
    char value[8] = {};
    g_loopback = GetEnvironmentVariableA("STEELBLADES_NET_LOOPBACK", value, sizeof value) && value[0] == '1';
    void* original = nullptr;
    if (PatchGameImport("WS2_32.dll", "#2", reinterpret_cast<void*>(&HookBind), &original)) g_bind = reinterpret_cast<BindFn>(original);
    if (PatchGameImport("WS2_32.dll", "#4", reinterpret_cast<void*>(&HookConnect), &original)) g_connect = reinterpret_cast<ConnectFn>(original);
    if (PatchGameImport("WS2_32.dll", "#13", reinterpret_cast<void*>(&HookListen), &original)) g_listen = reinterpret_cast<ListenFn>(original);
    Log("net: %s%s", g_bind ? "hooks installed" : "winsock imports not found", g_loopback ? ", test run: loopback only" : "");
}
