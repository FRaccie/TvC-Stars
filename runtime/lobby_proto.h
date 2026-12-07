/* TvC Stars online lobby protocol (UDP, little endian, packed). Shared by the game (net.c) and tools/lobby/lobby_server.c */
#pragma once
#include <stdint.h>
#define LB_PORT 27450
#define LB_NAME 16
#define LB_MAXROOMS 40
#define LB_TIMEOUT_MS 10000
enum{C_HELLO=0x40,C_LIST,C_HOST,C_UNHOST,C_KEEP,C_LEAVE,C_JOIN,C_MHELLO,C_RELAY,
     S_WELCOME=0x60,S_ROOMS,S_MATCH,S_GONE,S_WAIT,S_PEER,S_RELAY};
#pragma pack(push,1)
typedef struct{uint8_t t;uint64_t key;char name[LB_NAME];}LbHello;           /* key = game exe hash ^ protocol version */
typedef struct{uint8_t t;uint32_t id,pubip;uint16_t pubport;}LbWelcome;      /* ip/port in network order */
typedef struct{uint32_t id;char name[LB_NAME];}LbRoom;
typedef struct{uint8_t t,n;LbRoom r[LB_MAXROOMS];}LbRooms;
typedef struct{uint8_t t;uint32_t room;}LbJoin;
typedef struct{uint8_t t;uint64_t token;uint8_t role;char peer[LB_NAME];}LbMatch; /* role 1 host (P1), 2 guest (P2) */
typedef struct{uint8_t t;uint64_t token;uint8_t role;uint32_t lan;uint16_t lanp;}LbMHello;
typedef struct{uint8_t t;uint32_t ip;uint16_t port;uint32_t lan;uint16_t lanp;}LbPeer;
typedef struct{uint8_t t;uint64_t token;}LbRelayHdr;                          /* followed by the game packet */
#pragma pack(pop)
