#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* S7 memory areas (S7comm spec) */
#define S7_AREA_PE 0x81  /* inputs  (I) */
#define S7_AREA_PA 0x82  /* outputs (Q) */
#define S7_AREA_MK 0x83  /* markers (M) */
#define S7_AREA_DB 0x84  /* DB (S7-200 SMART: V = DB1) */

typedef struct {
    int sock;            /* TCP socket, <0 when disconnected */
    uint16_t seq;        /* S7 PDU sequence counter */
    uint16_t pdu_len;    /* negotiated PDU length */
} s7_client_t;

/* connect + ISO-on-TCP handshake + S7 negotiation */
esp_err_t s7_connect(s7_client_t *c, const char *ip, uint16_t port);

/* read `len` bytes starting at `start` (byte offset) */
esp_err_t s7_read(s7_client_t *c, uint8_t area, uint16_t db, uint16_t start,
                  uint16_t len, uint8_t *out);

/* write `len` bytes */
esp_err_t s7_write(s7_client_t *c, uint8_t area, uint16_t db, uint16_t start,
                   const uint8_t *in, uint16_t len);

void s7_disconnect(s7_client_t *c);

#ifdef __cplusplus
}
#endif
