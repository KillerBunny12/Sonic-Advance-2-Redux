// Virtual link cable over the internet: room code -> Firebase signalling -> UDP hole punching (see the notes in port_net.h).
#include <stdio.h>
#include <stdarg.h>
#include <time.h>
#include <string.h>
#include "platform/port_net.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET NetSock;
#define NET_BAD INVALID_SOCKET
#define NET_CLOSE closesocket
static unsigned NetNow(void) { return (unsigned)GetTickCount(); }
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
typedef int NetSock;
#define NET_BAD (-1)
#define NET_CLOSE close
static unsigned NetNow(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}
#endif

// Console log for the online features: "[net hh:mm:ss.mmm] text". The console window of the PC build shows it.
// Lines are coloured by topic when the console understands ANSI colours (Windows 10+ and most terminals).
#ifdef _WIN32
static HANDLE sNetCon;
#endif
static int NetColorOk(void)
{
    static int state = -1;
    if (state < 0) {
        state = 0;
#ifdef _WIN32
        {
            // Colours through the classic console API: works on every Windows console, with or without ANSI support.
            DWORD mode = 0;
            HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
            if (h == NULL || h == INVALID_HANDLE_VALUE || !GetConsoleMode(h, &mode))
                h = CreateFileA("CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
            if (h != NULL && h != INVALID_HANDLE_VALUE) {
                sNetCon = h;
                state = 1;
            }
        }
#else
        state = isatty(2) ? 1 : 0;
#endif
        if (getenv("SA2_NET_COLOR") != NULL)
            state = getenv("SA2_NET_COLOR")[0] != '0';
    }
    return state;
}

static const char *NetColorFor(const char *m)
{
    if (m[0] == '!')
        return "\x1b[1;31m"; // explicit: error
    if (m[0] == '~')
        return "\x1b[1;33m"; // explicit: warning / advice
    if (m[0] == '+')
        return "\x1b[1;32m"; // explicit: success
    if (strstr(m, "cannot") || strstr(m, "no answer") || strstr(m, "no connection") || strstr(m, "timed out") || strstr(m, "HTTP 4")
        || strstr(m, "HTTP 5") || strstr(m, "gave up") || strstr(m, "not available") || strstr(m, "missing"))
        return "\x1b[1;31m"; // red: problems
    if (strstr(m, "connected") || strstr(m, "engaged") || strstr(m, "published") || strstr(m, "answered") || strstr(m, "removed"))
        return "\x1b[1;32m"; // green: progress that worked
    if (strstr(m, "left") || strstr(m, "closed"))
        return "\x1b[1;33m"; // yellow: link ended
    if (strstr(m, "STUN"))
        return "\x1b[36m"; // cyan
    if (strstr(m, "story:"))
        return "\x1b[95m"; // light magenta
    if (strstr(m, "firebase") || strstr(m, "room") || strstr(m, "candidate"))
        return "\x1b[34;1m"; // blue
    return "\x1b[37m";
}

void Port_NetLog(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    unsigned t = NetNow();
    time_t wall = time(NULL);
    struct tm *lt = localtime(&wall);
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (NetColorOk()) {
#ifdef _WIN32
        {
            const char *c = NetColorFor(buf);
            WORD attr = 0x07; // white
            if (strcmp(c, "\x1b[1;31m") == 0)
                attr = 0x0C;
            else if (strcmp(c, "\x1b[1;32m") == 0)
                attr = 0x0A;
            else if (strcmp(c, "\x1b[1;33m") == 0)
                attr = 0x0E;
            else if (strcmp(c, "\x1b[36m") == 0)
                attr = 0x0B;
            else if (strcmp(c, "\x1b[95m") == 0)
                attr = 0x0D;
            else if (strcmp(c, "\x1b[34;1m") == 0)
                attr = 0x09;
            SetConsoleTextAttribute(sNetCon, 0x08); // dark grey time stamp
            fprintf(stderr, "[net %02d:%02d:%02d.%03u] ", lt ? lt->tm_hour : 0, lt ? lt->tm_min : 0, lt ? lt->tm_sec : 0, t % 1000);
            fflush(stderr);
            SetConsoleTextAttribute(sNetCon, attr);
            fprintf(stderr, "%s\n", buf + (buf[0] == '!' || buf[0] == '~' || buf[0] == '+' ? 1 : 0));
            fflush(stderr);
            SetConsoleTextAttribute(sNetCon, 0x07);
        }
#else
        fprintf(stderr, "\x1b[90m[net %02d:%02d:%02d.%03u]\x1b[0m %s%s\x1b[0m\n", lt ? lt->tm_hour : 0, lt ? lt->tm_min : 0, lt ? lt->tm_sec : 0, t % 1000, NetColorFor(buf), buf + (buf[0] == '!' || buf[0] == '~' || buf[0] == '+' ? 1 : 0));
#endif
    } else {
        fprintf(stderr, "[net %02d:%02d:%02d.%03u] %s\n", lt ? lt->tm_hour : 0, lt ? lt->tm_min : 0, lt ? lt->tm_sec : 0, t % 1000, buf + (buf[0] == '!' || buf[0] == '~' || buf[0] == '+' ? 1 : 0));
    }
    fflush(stderr);
}


#define PKT_HELLO 1
#define PKT_ACK 2
#define PKT_DATA 3
#define PKT_BYE 4
#define FRESH_MS 600 // how old the other player's data may be before the game treats it as missing (internet latency spikes)

struct NetPacket {
    unsigned char magic[4]; // "SA2N"
    unsigned char type, src, seq, loadReq;
    char code[8];
    unsigned char data[20];
};

static NetSock sSock = NET_BAD;
static int sHost, sConnected, sEngaged, sPeerGot, sPeerBye, sInit;
static char sCode[8];
static struct sockaddr_in sPeer;
static unsigned char sPeerData[20];
static unsigned sPeerStamp;
static unsigned char sSeq, sPeerSeq;
static int sPeerSeqValid;
static int sMode;
// Internet link: both sides open a free port, exchange candidate addresses and send HELLO to each other at the same time.
static int sPublished, sFetched, sNumCand, sLocalPort;
static struct sockaddr_in sCand[8];
static unsigned sLastKeep, sLastHello, sLastRx;
static char sLocalIp[20];

static int OpenSocket(void)
{
    struct sockaddr_in a;
#ifdef _WIN32
    u_long nb = 1;
    if (!sInit) {
        WSADATA wd;
        if (WSAStartup(MAKEWORD(2, 2), &wd) != 0)
            return 0;
        sInit = 1;
    }
#endif
    sSock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sSock == NET_BAD)
        return 0;
#ifdef _WIN32
    ioctlsocket(sSock, FIONBIO, &nb);
#else
    fcntl(sSock, F_SETFL, fcntl(sSock, F_GETFL, 0) | O_NONBLOCK);
#endif
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = 0; // any free port
    if (bind(sSock, (struct sockaddr *)&a, sizeof(a)) != 0) {
        NET_CLOSE(sSock);
        sSock = NET_BAD;
        return 0;
    }
    {
        struct sockaddr_in b;
#ifdef _WIN32
        int bl = (int)sizeof(b);
#else
        socklen_t bl = sizeof(b);
#endif
        sLocalPort = 0;
        if (getsockname(sSock, (struct sockaddr *)&b, &bl) == 0)
            sLocalPort = ntohs(b.sin_port);
    }
    return 1;
}

// ---- STUN client (RFC 5389, binding request only): learns the public address the NAT gives this very socket ----
#define STUN_COOKIE 0x2112A442u
#define STUN_IDLE 0
#define STUN_ASKING 1
#define STUN_DONE 2
#define STUN_FAILED 3
static int sStunState, sShown;
static volatile int sStunResolve; // 0 none, 1 resolving in the worker thread, 2 resolved, 3 failed
static struct sockaddr_in sStunResolved;
static void FbEnqueueResolve(const char *host, int port);
static struct sockaddr_in sStunAddr;
static unsigned char sStunTx[12];
static unsigned sStunLast;
static int sStunTries;
static char sPubIp[20];
static int sPubPort;

static void StunSend(void)
{
    unsigned char m[20];
    memset(m, 0, sizeof(m));
    m[0] = 0x00; // Binding Request
    m[1] = 0x01;
    m[4] = (unsigned char)(STUN_COOKIE >> 24);
    m[5] = (unsigned char)(STUN_COOKIE >> 16);
    m[6] = (unsigned char)(STUN_COOKIE >> 8);
    m[7] = (unsigned char)STUN_COOKIE;
    memcpy(&m[8], sStunTx, 12);
    sendto(sSock, (const char *)m, sizeof(m), 0, (const struct sockaddr *)&sStunAddr, sizeof(sStunAddr));
}

// Returns 1 if the datagram was a STUN message (handled or not), 0 if it is a game packet.
static int StunHandle(const unsigned char *b, int n)
{
    int pos;
    if (n < 20 || b[4] != 0x21 || b[5] != 0x12 || b[6] != 0xA4 || b[7] != 0x42)
        return 0;
    if (sStunState != STUN_ASKING || b[0] != 0x01 || b[1] != 0x01 || memcmp(&b[8], sStunTx, 12) != 0)
        return 1;
    pos = 20;
    while (pos + 4 <= n) {
        int type = (b[pos] << 8) | b[pos + 1], len = (b[pos + 2] << 8) | b[pos + 3];
        const unsigned char *v = &b[pos + 4];
        if (pos + 4 + len > n)
            break;
        if ((type == 0x0020 || type == 0x0001) && len >= 8 && v[1] == 0x01) { // IPv4
            unsigned port = (v[2] << 8) | v[3];
            unsigned char ip[4];
            memcpy(ip, &v[4], 4);
            if (type == 0x0020) { // XOR-MAPPED-ADDRESS
                port ^= (STUN_COOKIE >> 16);
                ip[0] ^= 0x21;
                ip[1] ^= 0x12;
                ip[2] ^= 0xA4;
                ip[3] ^= 0x42;
            }
            snprintf(sPubIp, sizeof(sPubIp), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
            sPubPort = (int)port;
            sStunState = STUN_DONE;
            return 1;
        }
        pos += 4 + ((len + 3) & ~3);
    }
    return 1;
}

// Starts asking a STUN server (e.g. "stun.l.google.com", 19302) through the game socket. Non-blocking: poll Port_NetStunState().
int Port_NetStunStart(const char *host, int port)
{
    struct addrinfo hints, *res = NULL;
    char ps[8];
    int i;
    if (sSock == NET_BAD)
        return 0;
    (void)hints;
    (void)res;
    (void)ps;
    memset(&sStunAddr, 0, sizeof(sStunAddr));
    sStunAddr.sin_family = AF_INET;
    sStunAddr.sin_port = htons((unsigned short)port);
    sStunResolve = 0;
    if (inet_addr(host) != INADDR_NONE) {
        sStunAddr.sin_addr.s_addr = inet_addr(host);
    } else {
        sStunResolve = 1; // DNS can be slow: look the name up in the worker thread
        FbEnqueueResolve(host, port);
    }
    for (i = 0; i < 12; i++)
        sStunTx[i] = (unsigned char)(rand() >> 3);
    sStunTries = 0;
    sStunLast = NetNow() - 1000;
    sPubIp[0] = '\0';
    sPubPort = 0;
    sStunState = STUN_ASKING;
    sShown = 0;
    Port_NetLog("STUN: asking %s:%d", host, port);
    return 1;
}

static void StunTick(void)
{
    if (sStunState == STUN_DONE && !sShown) {
        sShown = 1;
        Port_NetLog("STUN: public address %s:%d", sPubIp, sPubPort);
    }
    if (sStunState != STUN_ASKING)
        return;
    if (sStunResolve == 1)
        return;
    if (sStunResolve == 3) {
        Port_NetLog("~STUN: cannot resolve the server name (DNS). Without STUN only same-network play can work.");
        sStunResolve = 0;
        sStunState = STUN_FAILED;
        return;
    }
    if (sStunResolve == 2) {
        sStunAddr = sStunResolved;
        sStunResolve = 0;
    }
    if (NetNow() - sStunLast > 400) { // UDP can be lost: retry a few times
        if (++sStunTries > 6) {
            Port_NetLog("~STUN: no answer after 6 tries. UDP to the STUN server may be blocked by a firewall or network.");
            sStunState = STUN_FAILED;
            return;
        }
        sStunLast = NetNow();
        StunSend();
    }
}

int Port_NetStunState(void) // 0 idle, 1 asking, 2 done, 3 failed
{
    return sStunState;
}

int Port_NetPublicAddr(char *out, int size) // "a.b.c.d:port"; 1 if known
{
    if (sStunState != STUN_DONE)
        return 0;
    snprintf(out, (size_t)size, "%s:%d", sPubIp, sPubPort);
    return 1;
}

static void SendPkt(int type, const unsigned char *data, int loadReq, const struct sockaddr_in *to)
{
    struct NetPacket p;
    if (sSock == NET_BAD)
        return;
    memset(&p, 0, sizeof(p));
    memcpy(p.magic, "SA2N", 4);
    p.type = (unsigned char)type;
    p.src = (unsigned char)(sHost ? 0 : 1);
    p.seq = sSeq++;
    p.loadReq = (unsigned char)loadReq;
    snprintf(p.code, sizeof(p.code), "%s", sCode);
    if (data != NULL)
        memcpy(p.data, data, 20);
    sendto(sSock, (const char *)&p, sizeof(p), 0, (const struct sockaddr *)to, sizeof(*to));
}



// ---- Firebase Realtime Database (REST) signalling, run by a small worker thread so the game never waits for the network ----
// Rooms live at <db>/rooms/<CODE>.json as {"host":"ip:port ip:port","guest":"...","t":unix time}.
#define FB_DEFAULT_URL "https://sa2-online-default-rtdb.firebaseio.com"
#define FB_RING 4
#ifdef _WIN32
#include <winhttp.h>
typedef CRITICAL_SECTION FbLock;
#define FB_LOCK_INIT(l) InitializeCriticalSection(l)
#define FB_LOCK(l) EnterCriticalSection(l)
#define FB_UNLOCK(l) LeaveCriticalSection(l)
#else
#include <pthread.h>
typedef pthread_mutex_t FbLock;
#define FB_LOCK_INIT(l) pthread_mutex_init(l, NULL)
#define FB_LOCK(l) pthread_mutex_lock(l)
#define FB_UNLOCK(l) pthread_mutex_unlock(l)
#endif

struct FbJob {
    char method[8];
    char path[64];
    char body[300];
    int kind; // 1 PUT room, 2 GET room, 3 PATCH guest, 4 DELETE room
};
static struct FbJob sFbRing[FB_RING];
static int sFbHead, sFbTail, sFbStarted, sFbQuit;
static FbLock sFbLock;
static volatile int sFbPending;                   // queued or running
static volatile int sFbPutOk, sFbGetReady;        // results for the main thread
static volatile int sFbFails, sFbLastStatus;      // consecutive failed requests and the last status (0 = no connection)
static char sFbGetResp[512];

static const char *FbBaseUrl(void)
{
    const char *u = getenv("SA2_FIREBASE_URL");
    return (u != NULL && u[0] != '\0') ? u : FB_DEFAULT_URL;
}

// Splits "http(s)://host[:port]" into parts.
static int FbSplit(const char *url, int *secure, char *host, int hsz, int *port)
{
    const char *p = url, *e;
    *secure = 0;
    if (strncmp(p, "https://", 8) == 0) {
        *secure = 1;
        p += 8;
    } else if (strncmp(p, "http://", 7) == 0) {
        p += 7;
    } else {
        return 0;
    }
    e = p;
    while (*e != '\0' && *e != ':' && *e != '/')
        e++;
    if ((int)(e - p) <= 0 || (int)(e - p) >= hsz)
        return 0;
    memcpy(host, p, (size_t)(e - p));
    host[e - p] = '\0';
    *port = *secure ? 443 : 80;
    if (*e == ':')
        *port = atoi(e + 1);
    return 1;
}

// One blocking HTTP request (worker thread only). Returns the status code, 0 on a network error.
static int FbHttp(const char *method, const char *path, const char *body, char *out, int outsz)
{
    int secure, port, status = 0;
    char host[128];
    out[0] = '\0';
    if (!FbSplit(FbBaseUrl(), &secure, host, sizeof(host), &port))
        return 0;
#ifdef _WIN32
    {
        static HMODULE dll;
        static HINTERNET (WINAPI *pOpen)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
        static HINTERNET (WINAPI *pConnect)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
        static HINTERNET (WINAPI *pOpenReq)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD);
        static BOOL (WINAPI *pSend)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
        static BOOL (WINAPI *pRecv)(HINTERNET, LPVOID);
        static BOOL (WINAPI *pQuery)(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
        static BOOL (WINAPI *pRead)(HINTERNET, LPVOID, DWORD, LPDWORD);
        static BOOL (WINAPI *pClose)(HINTERNET);
        static BOOL (WINAPI *pTimeouts)(HINTERNET, int, int, int, int);
        static HINTERNET ses;
        wchar_t whost[128], wmethod[8], wpath[96];
        HINTERNET con, req;
        DWORD len = body ? (DWORD)strlen(body) : 0, code = 0, csz = sizeof(code), got = 0;
        int n = 0;
        if (dll == NULL) {
            dll = LoadLibraryA("winhttp.dll");
            if (dll == NULL) {
                Port_NetLog("http: winhttp.dll not available");
                return 0;
            }
            pOpen = (void *)GetProcAddress(dll, "WinHttpOpen");
            pConnect = (void *)GetProcAddress(dll, "WinHttpConnect");
            pOpenReq = (void *)GetProcAddress(dll, "WinHttpOpenRequest");
            pSend = (void *)GetProcAddress(dll, "WinHttpSendRequest");
            pRecv = (void *)GetProcAddress(dll, "WinHttpReceiveResponse");
            pQuery = (void *)GetProcAddress(dll, "WinHttpQueryHeaders");
            pRead = (void *)GetProcAddress(dll, "WinHttpReadData");
            pClose = (void *)GetProcAddress(dll, "WinHttpCloseHandle");
            pTimeouts = (void *)GetProcAddress(dll, "WinHttpSetTimeouts");
            if (!pOpen || !pConnect || !pOpenReq || !pSend || !pRecv || !pQuery || !pRead || !pClose) {
                Port_NetLog("http: winhttp.dll is missing functions");
                dll = NULL;
                return 0;
            }
            ses = pOpen(L"SA2Online/1.0", 0 /* default proxy */, NULL, NULL, 0);
        }
        if (ses == NULL)
            return 0;
        if (pTimeouts)
            pTimeouts(ses, 4000, 4000, 4000, 6000);
        MultiByteToWideChar(CP_UTF8, 0, host, -1, whost, 128);
        MultiByteToWideChar(CP_UTF8, 0, method, -1, wmethod, 8);
        MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 96);
        con = pConnect(ses, whost, (INTERNET_PORT)port, 0);
        if (con == NULL)
            return 0;
        req = pOpenReq(con, wmethod, wpath, NULL, NULL, NULL, secure ? 0x00800000 /* WINHTTP_FLAG_SECURE */ : 0);
        if (req != NULL) {
            if (pSend(req, L"Content-Type: application/json\r\n", (DWORD)-1, body ? (LPVOID)body : NULL, len, len, 0) && pRecv(req, NULL)) {
                pQuery(req, 19 /* STATUS_CODE */ | 0x20000000 /* NUMBER */, NULL, &code, &csz, NULL);
                status = (int)code;
                while (n < outsz - 1 && pRead(req, out + n, (DWORD)(outsz - 1 - n), &got) && got > 0)
                    n += (int)got;
                out[n] = '\0';
            }
            pClose(req);
        }
        pClose(con);
    }
#else
    if (secure) {
        Port_NetLog("http: https is only supported by the Windows build (this build can use http:// test servers)");
        return 0;
    }
    {
        struct addrinfo hints, *res = NULL;
        char ps[8], req[640], hdr[1024];
        int fd, n, total = 0, len = body ? (int)strlen(body) : 0;
        struct timeval tv = { 4, 0 };
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        snprintf(ps, sizeof(ps), "%d", port);
        if (getaddrinfo(host, ps, &hints, &res) != 0 || res == NULL)
            return 0;
        fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0 || connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
            if (fd >= 0)
                close(fd);
            freeaddrinfo(res);
            return 0;
        }
        freeaddrinfo(res);
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        snprintf(req, sizeof(req), "%s %s HTTP/1.0\r\nHost: %s\r\nContent-Type: application/json\r\nContent-Length: %d\r\n\r\n%s", method, path, host, len, body ? body : "");
        send(fd, req, strlen(req), 0);
        while (total < (int)sizeof(hdr) - 1 && (n = (int)recv(fd, hdr + total, sizeof(hdr) - 1 - total, 0)) > 0)
            total += n;
        close(fd);
        hdr[total] = '\0';
        if (strncmp(hdr, "HTTP/", 5) == 0) {
            const char *b = strstr(hdr, "\r\n\r\n");
            status = atoi(hdr + 9);
            if (b != NULL)
                snprintf(out, (size_t)outsz, "%s", b + 4);
        }
    }
#endif
    return status;
}

#ifdef _WIN32
static DWORD WINAPI FbWorker(LPVOID arg)
#else
static void *FbWorker(void *arg)
#endif
{
    (void)arg;
    while (!sFbQuit) {
        struct FbJob job;
        int have = 0;
        FB_LOCK(&sFbLock);
        if (sFbHead != sFbTail) {
            job = sFbRing[sFbHead];
            sFbHead = (sFbHead + 1) % FB_RING;
            have = 1;
        }
        FB_UNLOCK(&sFbLock);
        if (have && job.kind == 5) { // DNS lookup for STUN: host in path, port in body
            struct addrinfo hints, *res = NULL;
            memset(&hints, 0, sizeof(hints));
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_DGRAM;
            if (getaddrinfo(job.path, job.body, &hints, &res) == 0 && res != NULL) {
                memcpy(&sStunResolved, res->ai_addr, sizeof(sStunResolved));
                freeaddrinfo(res);
                sStunResolve = 2;
            } else {
                sStunResolve = 3;
            }
            sFbPending--;
        } else if (have) {
            char resp[512];
            int st = FbHttp(job.method, job.path, job.body[0] ? job.body : NULL, resp, sizeof(resp));
            if (st >= 200 && st < 300) {
                sFbFails = 0;
                if (job.kind == 1)
                    sFbPutOk = 1;
                if (job.kind == 2) {
                    snprintf(sFbGetResp, sizeof(sFbGetResp), "%s", resp);
                    sFbGetReady = 1;
                }
            } else {
                static unsigned sLastErr;
                unsigned now = NetNow();
                sFbLastStatus = st;
                sFbFails++;
                if (now - sLastErr > 3000) {
                    sLastErr = now;
                    if (st == 401 || st == 403)
                        Port_NetLog("~firebase: HTTP %d on %s %s - the database rules do not allow this (publish the rules for /rooms)", st, job.method, job.path);
                    else if (st == 0)
                        Port_NetLog("~firebase: no connection to %s (failure %d in a row)", FbBaseUrl(), sFbFails);
                    else
                        Port_NetLog("~firebase: HTTP %d for %s %s (failure %d in a row)", st, job.method, job.path, sFbFails);
                }
            }
            sFbPending--;
        } else {
#ifdef _WIN32
            Sleep(20);
#else
            usleep(20000);
#endif
        }
    }
#ifdef _WIN32
    return 0;
#else
    return NULL;
#endif
}

static void FbPush(int kind, const char *method, const char *path, const char *body)
{
    struct FbJob *j;
    if (!sFbStarted) {
        FB_LOCK_INIT(&sFbLock);
        sFbStarted = 1;
        sFbQuit = 0;
#ifdef _WIN32
        CreateThread(NULL, 0, FbWorker, NULL, 0, NULL);
#else
        {
            pthread_t th;
            pthread_create(&th, NULL, FbWorker, NULL);
            pthread_detach(th);
        }
#endif
    }
    FB_LOCK(&sFbLock);
    if ((sFbTail + 1) % FB_RING != sFbHead) {
        j = &sFbRing[sFbTail];
        snprintf(j->method, sizeof(j->method), "%s", method);
        snprintf(j->path, sizeof(j->path), "%s", path);
        snprintf(j->body, sizeof(j->body), "%s", body ? body : "");
        j->kind = kind;
        sFbTail = (sFbTail + 1) % FB_RING;
        sFbPending++;
    }
    FB_UNLOCK(&sFbLock);
}

static void FbEnqueueResolve(const char *host, int port)
{
    char b[8];
    snprintf(b, sizeof(b), "%d", port);
    FbPush(5, "X", host, b);
}

static void FbEnqueue(int kind, const char *method, const char *code, const char *body)
{
    char path[64];
    snprintf(path, sizeof(path), "/rooms/%s.json", code);
    FbPush(kind, method, path, body);
}

// Value of a JSON number field ("t"); 0 if missing.
static long FbNumber(const char *json, const char *key)
{
    char pat[20];
    const char *p;
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(json, pat);
    if (p == NULL)
        return 0;
    p += strlen(pat);
    while (*p == ' ')
        p++;
    if (*p++ != ':')
        return 0;
    while (*p == ' ')
        p++;
    return atol(p);
}

// Value of a JSON string field ("host" / "guest") in the room document; 1 if found.
static int FbField(const char *json, const char *key, char *out, int size)
{
    char pat[20];
    const char *p, *e;
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(json, pat);
    if (p == NULL)
        return 0;
    p += strlen(pat);
    while (*p == ' ')
        p++;
    if (*p++ != ':')
        return 0;
    while (*p == ' ')
        p++;
    if (*p++ != '"')
        return 0;
    e = strchr(p, '"');
    if (e == NULL || e == p || (int)(e - p) >= size)
        return 0;
    memcpy(out, p, (size_t)(e - p));
    out[e - p] = '\0';
    return 1;
}


// ---- Candidates ----
// The LAN address is found by "connecting" a UDP socket (nothing is sent): the OS tells which interface it would use.
static void FindLocalIp(void)
{
    NetSock t = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in d, me;
#ifdef _WIN32
    int ml = (int)sizeof(me);
#else
    socklen_t ml = sizeof(me);
#endif
    snprintf(sLocalIp, sizeof(sLocalIp), "127.0.0.1");
    if (t == NET_BAD)
        return;
    memset(&d, 0, sizeof(d));
    d.sin_family = AF_INET;
    d.sin_port = htons(9);
    d.sin_addr.s_addr = inet_addr("8.8.8.8");
    if (connect(t, (struct sockaddr *)&d, sizeof(d)) == 0 && getsockname(t, (struct sockaddr *)&me, &ml) == 0)
        snprintf(sLocalIp, sizeof(sLocalIp), "%s", inet_ntoa(me.sin_addr));
    NET_CLOSE(t);
}

// Candidate list as text: "ip:port ip:port" (public address from STUN first, then the LAN one)
int Port_NetCandidates(char *out, int size)
{
    char tmp[32];
    out[0] = '\0';
    if (Port_NetPublicAddr(tmp, sizeof(tmp)))
        snprintf(out + strlen(out), (size_t)size - strlen(out), "%s ", tmp);
    snprintf(out + strlen(out), (size_t)size - strlen(out), "%s:%d", sLocalIp, sLocalPort);
    return 1;
}

int Port_NetSetPeerCandidates(const char *list)
{
    char buf[256], *tok;
    sNumCand = 0;
    snprintf(buf, sizeof(buf), "%s", list);
    for (tok = strtok(buf, " "); tok != NULL && sNumCand < 8; tok = strtok(NULL, " ")) {
        char *colon = strrchr(tok, ':');
        struct sockaddr_in *c = &sCand[sNumCand];
        if (colon == NULL)
            continue;
        *colon = '\0';
        memset(c, 0, sizeof(*c));
        c->sin_family = AF_INET;
        c->sin_addr.s_addr = inet_addr(tok);
        c->sin_port = htons((unsigned short)atoi(colon + 1));
        if (c->sin_addr.s_addr == INADDR_NONE || c->sin_port == 0)
            continue;
        Port_NetLog("peer candidate %d: %s:%d", sNumCand, tok, atoi(colon + 1));
        sNumCand++;
    }
    return sNumCand;
}

static int SameAddr(const struct sockaddr_in *a, const struct sockaddr_in *b)
{
    return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}

static int IsPrivateAddr(const struct sockaddr_in *a)
{
    unsigned ip = ntohl(a->sin_addr.s_addr);
    return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 || (ip >> 16) == 0xC0A8 || (ip >> 24) == 127;
}

// ---- Status shown on screen (short) and errors (a box until the player presses A). The console gets the detailed version. ----
static int sError, sStatusLogged, sCodeTaken;
static unsigned sPubAt; // when the room became visible to others (host)
#define ROOM_TIMEOUT_MS 30000
static char sErrTitle[28], sErrL1[40], sErrL2[40];
static unsigned sJoinStart, sFetchedAt;
static int sStunWarned;

static void SetError(int code, const char *title, const char *l1, const char *l2)
{
    if (sError != 0)
        return;
    sError = code;
    snprintf(sErrTitle, sizeof(sErrTitle), "%s", title);
    snprintf(sErrL1, sizeof(sErrL1), "%s", l1);
    snprintf(sErrL2, sizeof(sErrL2), "%s", l2);
}

// Host: seconds left before the waiting room closes by itself (-1 = no countdown running)
int Port_NetRoomSecondsLeft(void)
{
    long left;
    if (sSock == NET_BAD || !sHost || !sPublished || sConnected || sError != 0)
        return -1;
    left = ROOM_TIMEOUT_MS - (long)(NetNow() - sPubAt);
    return left <= 0 ? 0 : (int)((left + 999) / 1000);
}

int Port_NetCodeTaken(void)
{
    return sCodeTaken;
}

int Port_NetError(void)
{
    return sError;
}

const char *Port_NetErrorText(int line)
{
    return line == 0 ? sErrTitle : (line == 1 ? sErrL1 : sErrL2);
}

void Port_NetErrorAck(void)
{
    sError = 0;
    sConnected = sEngaged = 0; // the link is over: closing it afterwards must not raise the same error again
}

// id of the current step: 1 finding address, 2 creating room, 3 room ready, 4 other player found, 5 connected, 6 looking for room
static int StatusId(void)
{
    if (sSock == NET_BAD)
        return 0;
    if (sConnected)
        return 5;
    if (Port_NetStunState() == STUN_ASKING)
        return 1;
    if (sHost) {
        if (!sPublished)
            return 2;
        return sFetched ? 4 : 3;
    }
    return sFetched ? 4 : 6;
}

const char *Port_NetStatusText(void)
{
    static const char *const t[7] = { "", "FINDING YOUR ADDRESS", "CREATING THE ROOM", "ROOM READY - WAITING", "PLAYER FOUND - LINKING", "CONNECTED", "LOOKING FOR THE ROOM" };
    return t[StatusId()];
}

static void LogStatusChange(void)
{
    int id = StatusId();
    if (id == sStatusLogged || id == 0)
        return;
    sStatusLogged = id;
    switch (id) {
        case 1:
            Port_NetLog("status: finding your public address (STUN). The other player needs it to reach you through your router.");
            break;
        case 2:
            Port_NetLog("status: creating room %s in the online service.", sCode);
            break;
        case 3:
            Port_NetLog("status: room %s is ready. Waiting for the other player to type the code.", sCode);
            break;
        case 4:
            Port_NetLog("status: the other player's addresses were received. Opening the direct link: both sides send packets to each other now.");
            break;
        case 6:
            Port_NetLog("status: looking for room %s in the online service.", sCode);
            break;
        default:
            break;
    }
}

// ---- Signalling + hole punching (called every frame while the link is being made) ----
static int sFbDeleted, sFbNeedPatch, sRoomPut, sCheckReq, sCheckDone;
static unsigned sFbLastPoll, sPutLast;
static char sMyCands[100];

static void PunchTick(void)
{
    unsigned now = NetNow();
    if (!sPublished && Port_NetStunState() != STUN_ASKING) {
        if (Port_NetStunState() == STUN_FAILED && !sStunWarned) {
            sStunWarned = 1;
            Port_NetLog("~STUN gave no address: only your local-network address will be offered. Players on the same network can still connect; over the internet it will probably fail.");
        }
        Port_NetCandidates(sMyCands, sizeof(sMyCands));
        if (!sHost) {
            sPublished = 1; // the guest answers after it has read the host's room
            Port_NetLog("my candidates: %s", sMyCands);
        } else if (!sCheckDone) { // first make sure nobody else is already using this code
            if (sFbPending == 0 && now - sPutLast > 2000) {
                sPutLast = now;
                sCheckReq = 1;
                FbEnqueue(2, "GET", sCode, NULL);
            }
        } else if (sFbPending == 0 && now - sPutLast > 2000) { // retried until Firebase accepts it
            char body[200];
            sPutLast = now;
            snprintf(body, sizeof(body), "{\"host\":\"%s\",\"t\":%lu}", sMyCands, (unsigned long)time(NULL));
            FbEnqueue(1, "PUT", sCode, body);
            sRoomPut = 1;
        }
    }
    if (sHost && !sPublished && sFbPutOk) {
        sPublished = 1;
        sPubAt = now;
        Port_NetLog("+room %s published to Firebase: %s", sCode, sMyCands);
    }
    if (sPublished && !sFetched && now - sFbLastPoll > (sHost ? 1000u : 2000u) && sFbPending == 0) {
        sFbLastPoll = now;
        FbEnqueue(2, "GET", sCode, NULL);
    }
    if (sFbGetReady && sHost && sCheckReq && !sCheckDone) {
        char other[120];
        long t = FbNumber(sFbGetResp, "t");
        long age = t ? (long)time(NULL) - t : 0;
        sFbGetReady = 0;
        if (FbField(sFbGetResp, "host", other, sizeof(other)) && age < 1800 && age > -1800) {
            Port_NetLog("~room code %s is already in use (created %ld s ago): choosing another one.", sCode, age);
            sCodeTaken = 1;
        } else {
            sCheckDone = 1;
            sPutLast = 0; // publish right away
            Port_NetLog("room code %s is free", sCode);
        }
    }
    if (sFbGetReady) {
        char other[120];
        sFbGetReady = 0;
        if (!sFetched && FbField(sFbGetResp, sHost ? "guest" : "host", other, sizeof(other))) {
            long t = FbNumber(sFbGetResp, "t");
            long age = t ? (long)time(NULL) - t : 0;
            if (!sHost && (age > 1800 || age < -1800)) {
                static unsigned sLastStale;
                if (now - sLastStale > 5000) {
                    sLastStale = now;
                    Port_NetLog("~room %s exists but its time stamp is %ld min old: it looks like a leftover (or the two PCs' clocks differ a lot). Ignoring it.", sCode, age / 60);
                }
            } else if (Port_NetSetPeerCandidates(other) > 0) {
                sFetched = 1;
                sFetchedAt = now;
                if (!sHost)
                    sFbNeedPatch = 1;
            }
        }
    }
    if (sFbNeedPatch && sFbPending == 0) {
        char body[200];
        sFbNeedPatch = 0;
        snprintf(body, sizeof(body), "{\"guest\":\"%s\"}", sMyCands);
        FbEnqueue(3, "PATCH", sCode, body);
        Port_NetLog("+answered the room with my candidates");
    }
    if (sHost && sConnected && sRoomPut && !sFbDeleted && sFbPending == 0) {
        sFbDeleted = 1;
        FbEnqueue(4, "DELETE", sCode, NULL);
        Port_NetLog("+connected: room %s removed from Firebase", sCode);
    }
    if (!sConnected) {
        if (sFetched && now - sLastHello > 200) {
            int i;
            sLastHello = now;
            for (i = 0; i < sNumCand; i++)
                SendPkt(PKT_HELLO, NULL, sMode, &sCand[i]);
        }
    } else if (now - sLastKeep > 1000) { // keeps the NAT hole open while nothing else is sent (menus, loading)
        sLastKeep = now;
        SendPkt(PKT_HELLO, NULL, sMode, &sPeer);
    }
}

static void PunchPacket(const struct NetPacket *p, const struct sockaddr_in *from)
{
    if (p->src == (unsigned char)(sHost ? 0 : 1))
        return; // our own role: not for us
    if (!sConnected) {
        if (p->type == PKT_HELLO || p->type == PKT_ACK) {
            sPeer = *from;
            sConnected = 1;
            sPeerBye = 0;
            sPeerSeqValid = 0;
            sLastKeep = sLastRx = NetNow();
            if (!sHost && p->src == 0)
                sMode = p->loadReq;
            Port_NetLog("+%s: connected with %s:%d (%s)", sHost ? "host" : "guest", inet_ntoa(from->sin_addr), ntohs(from->sin_port),
                        IsPrivateAddr(from) ? "same local network" : "over the internet, direct");
            if (p->type == PKT_HELLO)
                SendPkt(PKT_ACK, NULL, sMode, &sPeer);
        }
        return;
    }
    if (!SameAddr(from, &sPeer))
        return;
    sLastRx = NetNow();
    if (p->type == PKT_HELLO || p->type == PKT_ACK) {
        if (!sHost && p->src == 0)
            sMode = p->loadReq;
    } else if (p->type == PKT_DATA) {
        // old or duplicated datagrams (UDP may reorder) must not move the other player backwards
        if (!sPeerSeqValid || (signed char)(p->seq - sPeerSeq) > 0) {
            sPeerSeq = p->seq;
            sPeerSeqValid = 1;
            memcpy(sPeerData, p->data, 20);
            sPeerGot = 1;
            sPeerStamp = NetNow();
        }
    } else if (p->type == PKT_BYE) {
        if (!sPeerBye)
            Port_NetLog("~peer left (BYE received)");
        sPeerBye = 1;
    }
}

static void Pump(void)
{
    struct NetPacket p;
    struct sockaddr_in from;
    if (sSock == NET_BAD)
        return;
    for (;;) {
#ifdef _WIN32
        int fl = (int)sizeof(from);
#else
        socklen_t fl = sizeof(from);
#endif
        unsigned char raw[256];
        int n = (int)recvfrom(sSock, (char *)raw, sizeof(raw), 0, (struct sockaddr *)&from, &fl);
        if (n <= 0)
            break;
        if (StunHandle(raw, n))
            continue;
        if (n != (int)sizeof(p))
            continue;
        memcpy(&p, raw, sizeof(p));
        if (memcmp(p.magic, "SA2N", 4) != 0 || strncmp(p.code, sCode, sizeof(p.code)) != 0)
            continue;
        PunchPacket(&p, &from);
    }
}

static void Reset(void)
{
    sHost = sConnected = sEngaged = sPeerGot = sPeerBye = 0;
    sSeq = sPeerSeq = 0;
    sPeerSeqValid = 0;
    sMode = 0;
    memset(sPeerData, 0, sizeof(sPeerData));
    sLastHello = 0;
    sStunState = STUN_IDLE;
    sPublished = sFetched = sNumCand = 0;
    sFbDeleted = sFbNeedPatch = sRoomPut = 0;
    sCheckReq = sCheckDone = sCodeTaken = 0;
    sFbLastPoll = sPutLast = 0;
    sFbGetReady = 0;
    sFbPutOk = 0;
    sFbFails = 0;
    sLastKeep = sLastRx = 0;
    sStatusLogged = 0;
    sStunWarned = 0;
    sPubAt = 0;
}

static void StunFromEnv(const char *spec) // "host:port"
{
    char h[64];
    int pt = 3478;
    snprintf(h, sizeof(h), "%s", spec);
    if (strchr(h, ':') != NULL) {
        pt = atoi(strchr(h, ':') + 1);
        *strchr(h, ':') = '\0';
    }
    Port_NetStunStart(h, pt);
}

static void BeginLink(void)
{
    FindLocalIp();
    StunFromEnv(getenv("SA2_STUN") != NULL ? getenv("SA2_STUN") : "stun.l.google.com:19302");
}

int Port_NetHost(const char *code)
{
    Port_NetClose();
    Reset();
    sError = 0;
    snprintf(sCode, sizeof(sCode), "%s", code);
    sHost = 1;
    if (!OpenSocket()) {
        Port_NetLog("!host: cannot open a UDP socket for room %s (the network is not available or the firewall blocks the game)", sCode);
        SetError(NET_ERR_SOCKET, "NETWORK ERROR", "COULD NOT OPEN A", "NETWORK PORT");
        Reset();
        return 0;
    }
    Port_NetLog("host: room %s, UDP port %d", sCode, sLocalPort);
    BeginLink();
    return 1;
}

int Port_NetJoin(const char *code)
{
    Port_NetClose();
    Reset();
    sError = 0;
    snprintf(sCode, sizeof(sCode), "%s", code);
    sHost = 0;
    if (!OpenSocket()) {
        Port_NetLog("!join: cannot open a UDP socket (the network is not available or the firewall blocks the game)");
        SetError(NET_ERR_SOCKET, "NETWORK ERROR", "COULD NOT OPEN A", "NETWORK PORT");
        Reset();
        return 0;
    }
    sJoinStart = NetNow();
    Port_NetLog("join: looking for room %s, UDP port %d", sCode, sLocalPort);
    BeginLink();
    return 1;
}

// Checks the health of the link; called every frame (menus and game). Errors are raised once and wait for Port_NetErrorAck().
void Port_NetWatch(void)
{
    unsigned now = NetNow();
    if (sSock == NET_BAD || sError != 0)
        return;
    if (!sConnected) {
        if (sFbFails >= 3) {
            if (sFbLastStatus == 401 || sFbLastStatus == 403) {
                Port_NetLog("!ERROR: the online service refused the request (HTTP %d).", (int)sFbLastStatus);
                Port_NetLog("~  The Firebase database rules do not allow reading/writing /rooms. Publish the rules from the guide in the Firebase console (Realtime Database > Rules).");
                SetError(NET_ERR_FIREBASE_REFUSED, "SERVER REFUSED", "THE DATABASE RULES DO", "NOT ALLOW ROOMS");
            } else {
                Port_NetLog("!ERROR: cannot reach the online service at %s (%d failed requests, last status %d).", FbBaseUrl(), (int)sFbFails, (int)sFbLastStatus);
                Port_NetLog("~  Check: 1) your internet connection works  2) a firewall or antivirus is not blocking this game  3) the network (school, work) does not block Google/Firebase.");
                Port_NetLog("~  Press A in the game to go back to the menu and try again.");
                SetError(NET_ERR_FIREBASE_DOWN, "NO ONLINE SERVICE", "CHECK YOUR INTERNET", "AND YOUR FIREWALL");
            }
            return;
        }
        if (sHost && sPublished && now - sPubAt > ROOM_TIMEOUT_MS) {
            Port_NetLog("~room %s closed: nobody joined in %d seconds. Press A in the game to go back; create a new room and share the new code.", sCode, ROOM_TIMEOUT_MS / 1000);
            SetError(NET_ERR_ROOM_TIMEOUT, "ROOM CLOSED", "NOBODY JOINED IN", "30 SECONDS");
            return;
        }
        if (!sHost && !sFetched && now - sJoinStart > 25000) {
            Port_NetLog("!ERROR: room %s was not found after 25 seconds.", sCode);
            Port_NetLog("~  Check: the code is typed exactly as on the host's screen; the host is still on the 'waiting' screen; the host's console shows 'room %s published'.", sCode);
            SetError(NET_ERR_ROOM_NOT_FOUND, "ROOM NOT FOUND", "CHECK THE CODE AND THAT", "THE HOST IS WAITING");
            return;
        }
        if (sFetched && now - sFetchedAt > 20000) {
            int i;
            Port_NetLog("!ERROR: could not open a direct connection in 20 seconds. Tried %d address(es) of the other player:", sNumCand);
            for (i = 0; i < sNumCand; i++)
                Port_NetLog("!  - %s:%d", inet_ntoa(sCand[i].sin_addr), ntohs(sCand[i].sin_port));
            Port_NetLog("~  Both players reached the online service, but the UDP packets did not get through. Usual cause: a router (or a mobile / CGNAT network) that blocks direct connections.");
            Port_NetLog("~  Try: both on the same network; another network or a phone hotspot; a VPN such as Radmin, Tailscale or ZeroTier; allow the game in the Windows firewall (private AND public networks).");
            SetError(NET_ERR_CONNECT_TIMEOUT, "COULD NOT CONNECT", "A ROUTER BLOCKS THE", "DIRECT CONNECTION");
            return;
        }
    } else if (sEngaged) {
        if (sPeerBye) {
            Port_NetLog("~the other player left the game.");
            SetError(NET_ERR_PEER_LEFT, "PLAYER LEFT", "THE OTHER PLAYER", "LEFT THE GAME");
            return;
        }
        if (now - sLastRx > 6000) {
            Port_NetLog("!ERROR: no data from the other player for 6 seconds. Their game may have closed or crashed, their internet dropped, or their PC went to sleep.");
            SetError(NET_ERR_LINK_LOST, "CONNECTION LOST", "NO DATA FROM THE", "OTHER PLAYER");
            return;
        }
        if (now - sLastKeep > 1000) { // keeps the NAT hole open and the other side's timer fed even if the game sends nothing
            sLastKeep = now;
            SendPkt(PKT_HELLO, NULL, sMode, &sPeer);
        }
    }
}

void Port_NetPoll(void)
{
    if (sSock == NET_BAD)
        return;
    Pump();
    StunTick();
    PunchTick();
    LogStatusChange();
    Port_NetWatch();
}

void Port_NetSetMode(int mode)
{
    sMode = mode;
}

int Port_NetGetMode(void)
{
    return sMode;
}

int Port_NetConnected(void)
{
    return sConnected;
}

int Port_NetIsHost(void)
{
    return sHost;
}

int Port_NetId(void)
{
    return sHost ? 0 : 1;
}

void Port_NetEngage(void)
{
    if (sConnected && !sEngaged) {
        Port_NetLog("+link engaged: game session starts (%s)", sHost ? "host" : "guest");
        sLastRx = NetNow();
    }
    sEngaged = sConnected;
}

int Port_NetEngaged(void)
{
    return sEngaged;
}

void Port_NetClose(void)
{
    // The game itself closes the link when it notices the other player is gone: make sure the player is told why.
    if (sSock != NET_BAD && sEngaged && sConnected && sError == 0) {
        if (sPeerBye) {
            Port_NetLog("~the other player left the game.");
            SetError(NET_ERR_PEER_LEFT, "PLAYER LEFT", "THE OTHER PLAYER", "LEFT THE GAME");
        } else if (NetNow() - sLastRx > 2500) {
            Port_NetLog("!ERROR: the link closed because no data came from the other player for %u ms. Their game may have closed or crashed, their internet dropped, or their PC went to sleep.", NetNow() - sLastRx);
            SetError(NET_ERR_LINK_LOST, "CONNECTION LOST", "NO DATA FROM THE", "OTHER PLAYER");
        }
    }
    if (sHost && sRoomPut && !sFbDeleted && sSock != NET_BAD) {
        FbEnqueue(4, "DELETE", sCode, NULL); // leaving: take the room down
        Port_NetLog("room %s removed from Firebase", sCode);
    }
    if (sSock != NET_BAD) {
        Port_NetLog("link closed%s", sConnected ? " (was connected)" : "");
        if (sConnected) {
            int i;
            for (i = 0; i < 3; i++)
                SendPkt(PKT_BYE, NULL, 0, &sPeer);
        }
        NET_CLOSE(sSock);
        sSock = NET_BAD;
    }
    Reset();
}

unsigned Port_NetExchange(const unsigned char *send20, unsigned char *recv4x20, unsigned *connectedMask, int loadRequest)
{
    int me = Port_NetId(), peer = 1 - me;
    unsigned mask = 1u << me, conn = 1u << me;
    Pump();
    SendPkt(PKT_DATA, send20, loadRequest, &sPeer);
    memcpy(&recv4x20[me * 20], send20, 20);
    if (sPeerGot && !sPeerBye) {
        memcpy(&recv4x20[peer * 20], sPeerData, 20);
        conn |= 1u << peer;
        if (NetNow() - sPeerStamp < FRESH_MS)
            mask |= 1u << peer;
    }
    *connectedMask = conn;
    return mask;
}
