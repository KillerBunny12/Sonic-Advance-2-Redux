#ifndef GUARD_PORT_NET_H
#define GUARD_PORT_NET_H

// Virtual link cable over UDP (PC port only). Independent of the game's headers.
// Flow: host = Port_NetHost(code); joiner = Port_NetJoin(code); both call Port_NetPoll() every frame until
// Port_NetConnected(); then Port_NetEngage() and the game's own multi-play code runs on top (see MultiSioMain).

int Port_NetHost(const char *code); // 1 = room created (code reserved), 0 = failed
int Port_NetJoin(const char *code); // 1 = searching started
void Port_NetPoll(void);
int Port_NetConnected(void);
int Port_NetIsHost(void);
int Port_NetId(void); // 0 host, 1 guest
void Port_NetSetMode(int mode); // host: game mode of the room (sent to the guest with the handshake)
int Port_NetGetMode(void);      // guest: mode announced by the host
void Port_NetEngage(void);
int Port_NetEngaged(void);
void Port_NetClose(void);
// Short status line for the on-screen box (empty when idle) and errors shown as a box until the player presses A.
#define NET_ERR_NONE 0
#define NET_ERR_FIREBASE_DOWN 1
#define NET_ERR_FIREBASE_REFUSED 2
#define NET_ERR_ROOM_NOT_FOUND 3
#define NET_ERR_CONNECT_TIMEOUT 4
#define NET_ERR_LINK_LOST 5
#define NET_ERR_PEER_LEFT 6
#define NET_ERR_SOCKET 7
#define NET_ERR_ROOM_TIMEOUT 8
int Port_NetRoomSecondsLeft(void); // host: countdown of the waiting room, -1 = none
const char *Port_NetStatusText(void);
int Port_NetCodeTaken(void);              // host: the chosen room code is already used by someone else, pick another and call Port_NetHost() again
int Port_NetError(void);                 // NET_ERR_*, 0 = none
const char *Port_NetErrorText(int line); // 0 title, 1 and 2 detail lines
void Port_NetErrorAck(void);
void Port_NetWatch(void); // health checks (timeouts, link lost); Port_NetPoll() calls it, the game calls it every frame while playing
// Candidate addresses: ours and the other player's, as "ip:port ip:port".
int Port_NetCandidates(char *out, int size);
int Port_NetSetPeerCandidates(const char *list);
void Port_NetLog(const char *fmt, ...); // timestamped line on the console (stderr)
// STUN: learn the public address (as seen from the internet) of the game's UDP socket. Needs an open socket (after Host/Join).
int Port_NetStunStart(const char *host, int port);
int Port_NetStunState(void); // 0 idle, 1 asking, 2 done, 3 failed
int Port_NetPublicAddr(char *out, int size); // "a.b.c.d:port"; 1 if known
// One link "frame": sends the 20-byte block, fills recv[4][20] and returns a bit mask of the players whose data is fresh.
unsigned Port_NetExchange(const unsigned char *send20, unsigned char *recv4x20, unsigned *connectedMask, int loadRequest);

#endif
