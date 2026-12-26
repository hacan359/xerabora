/* The part of the UDP stack's interface that raudp.c uses. */
#ifndef MSTACK_STUB_H
#define MSTACK_STUB_H
#include "ee.h"
typedef struct { int unused; } udp_socket_t;
typedef struct { unsigned char b[42]; } udp_packet_t;
typedef int (*udp_port_handler)(udp_socket_t *, void *, const uint8_t *, uint16_t);
udp_socket_t *udp_bind(uint16_t, udp_port_handler, void *);
void udp_packet_init(udp_packet_t *, uint32_t, uint16_t);
int udp_packet_send_ll(udp_socket_t *, udp_packet_t *, uint16_t, const void *, uint16_t);
#endif
