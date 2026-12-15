/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO CM33 <-> CM55 IPC — WiFi command/scan/status channel.
 *
 * This is an ADDITIVE overlay on the existing bento_ipc status channel
 * (bento_ipc.h). It reuses the exact same SPSC shared-SRAM rings, the same
 * 144-byte slot, the same CRC32 framing and the same version word; it only
 * introduces three new leading-magic discriminators so the ring can carry
 * WiFi traffic alongside the untouched sensor (BENTO_IPC_MAGIC) and
 * net-event (BENTO_IPC_NET_MAGIC) kinds.
 *
 * Directions (which core sends which kind):
 *   - CM55 UI  -> CM33 radio : bento_wifi_cmd_msg    (SCAN/CONNECT/DISCONNECT)
 *   - CM33 radio -> CM55 UI  : bento_wifi_scan_msg   (chunked scan results)
 *   - CM33 radio -> CM55 UI  : bento_wifi_status_msg (link state + epoch time)
 *
 * SLOT FIT. The full scan table ipc_wifi_scan_t is ~644 B and does NOT fit
 * one 144-byte slot. Rather than shrink the per-network record (which would
 * break the aic_wifi_update_networks(ipc_wifi_scan_t*) UI contract), the
 * scan result is CHUNKED: each bento_wifi_scan_msg carries the ORIGINAL,
 * byte-identical ipc_wifi_network_t records, BENTO_IPC_WIFI_NETS_PER_MSG (3)
 * at a time, wire size 140 B <= 144 B slot. Up to WIFI_SCAN_MAX_NETWORKS
 * (16) networks => at most 6 chunks per scan. The receiver reassembles the
 * chunks back into a plain ipc_wifi_scan_t with bento_ipc_wifi_scan_accumulate().
 *
 * TYPE SOURCING / INCLUDE ORDER. The base WiFi enums and ipc_wifi_* records
 * are copied verbatim from the UI's wifi_shared_compat.h so this module is
 * self-contained. They are wrapped in `#ifndef WIFI_SHARED_COMPAT_H` so that
 * a translation unit which also pulls in the UI header (aic_wifi.h ->
 * wifi_shared_compat.h) does not double-define them. In such a TU include
 * the UI header (aic_wifi.h / wifi_shared_compat.h) BEFORE this one.
 */

#ifndef BENTO_IPC_WIFI_H_
#define BENTO_IPC_WIFI_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include <bento_ipc/bento_ipc.h> /* BENTO_IPC_VERSION, stats */

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------------------
 * Base WiFi types — identical to wifi_shared_compat.h. Skipped when that
 * header is already in scope so the two never collide.
 * ------------------------------------------------------------------------- */
#ifndef WIFI_SHARED_COMPAT_H

#define WIFI_SSID_MAX_LEN       (33U)
#define WIFI_PASSWORD_MAX_LEN   (65U)
#define WIFI_SCAN_MAX_NETWORKS  (16U)
#define WIFI_MAC_ADDR_LEN       (6U)
#define WIFI_IP_ADDR_LEN        (4U)

typedef enum {
	WIFI_SECURITY_OPEN          = 0,
	WIFI_SECURITY_WEP           = 1,
	WIFI_SECURITY_WPA           = 2,
	WIFI_SECURITY_WPA2          = 3,
	WIFI_SECURITY_WPA3          = 4,
	WIFI_SECURITY_WPA_WPA2      = 5,
	WIFI_SECURITY_WPA2_WPA3     = 6,
	WIFI_SECURITY_ENTERPRISE    = 7,
	WIFI_SECURITY_UNKNOWN       = 0xFF
} wifi_security_t;

typedef enum {
	WIFI_BAND_2_4GHZ    = 0,
	WIFI_BAND_5GHZ      = 1,
	WIFI_BAND_6GHZ      = 2,
	WIFI_BAND_UNKNOWN   = 0xFF
} wifi_band_t;

typedef enum {
	WIFI_STATE_DISCONNECTED     = 0,
	WIFI_STATE_CONNECTING       = 1,
	WIFI_STATE_CONNECTED        = 2,
	WIFI_STATE_DISCONNECTING    = 3,
	WIFI_STATE_SCANNING         = 4,
	WIFI_STATE_ERROR            = 5
} wifi_state_t;

typedef enum {
	WIFI_ERR_NONE               = 0,
	WIFI_ERR_TIMEOUT            = 1,
	WIFI_ERR_AUTH_FAILED        = 2,
	WIFI_ERR_NO_AP              = 3,
	WIFI_ERR_CONNECTION_LOST    = 4,
	WIFI_ERR_DRIVER             = 5,
	WIFI_ERR_SCAN_FAILED        = 6,
	WIFI_ERR_DHCP_FAILED        = 7,
	WIFI_ERR_UNKNOWN            = 0xFF
} wifi_error_t;

typedef struct __attribute__((packed)) {
	char        ssid[WIFI_SSID_MAX_LEN];
	int8_t      rssi;
	uint8_t     security;
	uint8_t     channel;
	uint8_t     band;
	uint8_t     flags; /* bit0=connected, bit1=saved */
	uint8_t     reserved[2];
} ipc_wifi_network_t;

typedef struct __attribute__((packed)) {
	uint8_t             count;
	int8_t              connected_idx;
	uint8_t             reserved[2];
	ipc_wifi_network_t  networks[WIFI_SCAN_MAX_NETWORKS];
} ipc_wifi_scan_t;

typedef struct __attribute__((packed)) {
	uint8_t     dhcp_enabled;
	uint8_t     reserved[3];
	uint8_t     ip_addr[WIFI_IP_ADDR_LEN];
	uint8_t     subnet[WIFI_IP_ADDR_LEN];
	uint8_t     gateway[WIFI_IP_ADDR_LEN];
	uint8_t     dns1[WIFI_IP_ADDR_LEN];
	uint8_t     dns2[WIFI_IP_ADDR_LEN];
	uint32_t    lease_time;
} ipc_wifi_tcpip_t;

#endif /* WIFI_SHARED_COMPAT_H */

/* ---------------------------------------------------------------------------
 * Wire discriminators. Same "BNxx" convention as bento_ipc.h: the four ASCII
 * bytes laid out in memory, read back as a little-endian u32.
 *   "BNWC" -> WiFi command   (CM55 -> CM33)
 *   "BNWS" -> WiFi scan chunk (CM33 -> CM55)
 *   "BNWT" -> WiFi status/time (CM33 -> CM55)
 * ------------------------------------------------------------------------- */
#define BENTO_IPC_WIFI_CMD_MAGIC   0x43574E42u /* 'B','N','W','C' */
#define BENTO_IPC_WIFI_SCAN_MAGIC  0x53574E42u /* 'B','N','W','S' */
#define BENTO_IPC_WIFI_STAT_MAGIC  0x54574E42u /* 'B','N','W','T' */

/* Original ipc_wifi_network_t records carried per scan chunk. 3 * 40 B + a
 * 16 B header + 4 B CRC = 140 B, which fits the existing 144 B ring slot.
 */
#define BENTO_IPC_WIFI_NETS_PER_MSG 3U

/* Ceil(16 / 3) = 6 chunks is the worst case for a full 16-network table. */
#define BENTO_IPC_WIFI_MAX_CHUNKS \
	((WIFI_SCAN_MAX_NETWORKS + BENTO_IPC_WIFI_NETS_PER_MSG - 1U) / \
	 BENTO_IPC_WIFI_NETS_PER_MSG)

/* ---------------------------------------------------------------------------
 * Command message: CM55 UI -> CM33 radio.
 * ------------------------------------------------------------------------- */
enum bento_wifi_cmd {
	BENTO_WIFI_CMD_NONE       = 0,
	BENTO_WIFI_CMD_SCAN       = 1, /* start a scan; ssid/psk ignored     */
	BENTO_WIFI_CMD_CONNECT    = 2, /* join ssid with psk (psk empty=open)*/
	BENTO_WIFI_CMD_DISCONNECT = 3, /* drop the current link              */
};

struct bento_wifi_cmd_msg {
	uint32_t magic;    /* BENTO_IPC_WIFI_CMD_MAGIC */
	uint16_t ver;      /* BENTO_IPC_VERSION        */
	uint16_t seq;      /* assigned by the transport */
	uint8_t  cmd;      /* enum bento_wifi_cmd       */
	uint8_t  flags;    /* reserved (0); bit0 could mark a hidden SSID */
	uint8_t  ssid_len; /* strlen(ssid), 0..WIFI_SSID_MAX_LEN-1        */
	uint8_t  psk_len;  /* strlen(psk),  0..WIFI_PASSWORD_MAX_LEN-1    */
	char     ssid[WIFI_SSID_MAX_LEN];     /* NUL-terminated */
	char     psk[WIFI_PASSWORD_MAX_LEN];  /* NUL-terminated */
} __attribute__((packed));

#define BENTO_IPC_WIFI_CMD_WIRE_SIZE \
	(sizeof(struct bento_wifi_cmd_msg) + sizeof(uint32_t))

/* ---------------------------------------------------------------------------
 * Scan-result chunk: CM33 radio -> CM55 UI.
 *
 * The full table is split into `nchunks` messages sharing one `scan_id`
 * generation. `base_idx` is the position of nets[0] in the reassembled
 * table (== chunk_idx * BENTO_IPC_WIFI_NETS_PER_MSG). A count==0 scan is
 * still sent as a single chunk (n=0, nchunks=1) so the UI clears its list.
 * ------------------------------------------------------------------------- */
struct bento_wifi_scan_msg {
	uint32_t magic;         /* BENTO_IPC_WIFI_SCAN_MAGIC */
	uint16_t ver;           /* BENTO_IPC_VERSION         */
	uint16_t seq;           /* assigned by the transport */
	uint8_t  scan_id;       /* generation, 1..255, bumped each new scan  */
	uint8_t  total;         /* total nets in this scan (<= 16)           */
	uint8_t  chunk_idx;     /* 0-based chunk number                      */
	uint8_t  nchunks;       /* total chunks for this scan_id             */
	uint8_t  n;             /* nets in THIS chunk (<= NETS_PER_MSG)      */
	int8_t   connected_idx; /* connected net index in full list, -1 none */
	uint8_t  base_idx;      /* index of nets[0] in the full list         */
	uint8_t  rsvd;          /* pad to 4-byte alignment; must be 0        */
	ipc_wifi_network_t nets[BENTO_IPC_WIFI_NETS_PER_MSG];
} __attribute__((packed));

#define BENTO_IPC_WIFI_SCAN_WIRE_SIZE \
	(sizeof(struct bento_wifi_scan_msg) + sizeof(uint32_t))

/* ---------------------------------------------------------------------------
 * Status/time message: CM33 radio -> CM55 UI.
 *
 * Carries the current link state plus (optionally) a wall-clock epoch so the
 * dormant top-bar clock path in bento_ui gets its TIME FEED. `flags` says
 * which optional fields are populated.
 * ------------------------------------------------------------------------- */
#define BENTO_WIFI_STAT_FLAG_TIME_VALID 0x01 /* epoch_ms / tz_offset_sec set */
#define BENTO_WIFI_STAT_FLAG_IP_VALID   0x02 /* ip_addr/gateway/dns1 set     */

struct bento_wifi_status_msg {
	uint32_t magic;    /* BENTO_IPC_WIFI_STAT_MAGIC */
	uint16_t ver;      /* BENTO_IPC_VERSION         */
	uint16_t seq;      /* assigned by the transport */
	uint8_t  state;    /* wifi_state_t              */
	uint8_t  err;      /* wifi_error_t              */
	int8_t   rssi;     /* connected AP RSSI, 0 if n/a */
	uint8_t  band;     /* wifi_band_t               */
	uint8_t  channel;  /* connected channel, 0 if n/a */
	uint8_t  security; /* wifi_security_t           */
	uint8_t  flags;    /* BENTO_WIFI_STAT_FLAG_*    */
	uint8_t  ssid_len; /* strlen(ssid)             */
	char     ssid[WIFI_SSID_MAX_LEN];  /* connected SSID, NUL-terminated */
	uint8_t  ip_addr[WIFI_IP_ADDR_LEN];
	uint8_t  gateway[WIFI_IP_ADDR_LEN];
	uint8_t  dns1[WIFI_IP_ADDR_LEN];
	int32_t  tz_offset_sec; /* local offset already implied by epoch use  */
	uint64_t epoch_ms;      /* UTC ms since 1970 when TIME_VALID          */
} __attribute__((packed));

#define BENTO_IPC_WIFI_STAT_WIRE_SIZE \
	(sizeof(struct bento_wifi_status_msg) + sizeof(uint32_t))

/* ---------------------------------------------------------------------------
 * Pure protocol (proto.c) — no OS deps, host-unit-testable. Same CRC32 frame
 * and error codes as bento_ipc_encode/decode:
 *   encode: bytes written (WIRE_SIZE) or 0 on short buffer.
 *   decode: 0 ok, -1 short, -2 bad magic, -3 bad version, -4 bad CRC.
 * ------------------------------------------------------------------------- */
size_t bento_ipc_wifi_cmd_encode(const struct bento_wifi_cmd_msg *msg,
				 uint8_t *buf, size_t buf_len);
int    bento_ipc_wifi_cmd_decode(const uint8_t *buf, size_t len,
				 struct bento_wifi_cmd_msg *out);

size_t bento_ipc_wifi_scan_encode(const struct bento_wifi_scan_msg *msg,
				  uint8_t *buf, size_t buf_len);
int    bento_ipc_wifi_scan_decode(const uint8_t *buf, size_t len,
				  struct bento_wifi_scan_msg *out);

size_t bento_ipc_wifi_status_encode(const struct bento_wifi_status_msg *msg,
				    uint8_t *buf, size_t buf_len);
int    bento_ipc_wifi_status_decode(const uint8_t *buf, size_t len,
				    struct bento_wifi_status_msg *out);

/*
 * Reassemble scan chunks into a plain ipc_wifi_scan_t (pure, no state kept
 * outside `accum`). Call once per received chunk in ring order. `accum` is
 * reset when a chunk with chunk_idx==0 or a new scan_id arrives; it uses
 * accum->reserved[0]=scan_id and accum->reserved[1]=chunks_seen as scratch.
 * Returns true when the final chunk of the scan has been merged, at which
 * point `accum` is a complete table ready for aic_wifi_update_networks().
 */
bool bento_ipc_wifi_scan_accumulate(ipc_wifi_scan_t *accum,
				    const struct bento_wifi_scan_msg *chunk);

/* ---------------------------------------------------------------------------
 * Transport (shmem.c) — reuses the same rings as bento_ipc_*.
 * ------------------------------------------------------------------------- */

/* CM55 -> CM33: send a raw command struct (magic/ver/seq filled in for you).
 * Convenience wrappers cover the three concrete commands.
 * Returns 0, -ENODEV (no window), -ENOSPC (ring full).
 */
int bento_ipc_send_wifi_cmd(const struct bento_wifi_cmd_msg *cmd);
int bento_ipc_send_wifi_scan_cmd(void);
int bento_ipc_send_wifi_connect(const char *ssid, const char *psk);
int bento_ipc_send_wifi_disconnect(void);

/* CM33 -> CM55: hand the FULL scan table; the transport bumps the scan_id
 * generation and splits it into chunks internally, pushing each to the ring.
 * count is clamped to WIFI_SCAN_MAX_NETWORKS. Returns 0, or -ENODEV/-ENOSPC
 * (if the ring fills mid-scan the already-queued chunks stay valid; the
 * receiver's accumulate() simply never completes and is superseded by the
 * next full scan).
 */
int bento_ipc_send_wifi_scan(const ipc_wifi_scan_t *scan);

/* CM33 -> CM55: publish link status and/or wall-clock time.
 * Returns 0, -ENODEV, -ENOSPC.
 */
int bento_ipc_send_wifi_status(const struct bento_wifi_status_msg *st);

/* Receive callbacks, drained by bento_ipc_rx_poll() (same poll loop as the
 * sensor/net kinds). Single slot each, last registration wins, NULL to clear.
 * Payload pointer is valid only for the duration of the call.
 */
typedef void (*bento_ipc_wifi_cmd_cb_t)(const struct bento_wifi_cmd_msg *cmd,
					void *user);
typedef void (*bento_ipc_wifi_scan_cb_t)(const struct bento_wifi_scan_msg *chunk,
					 void *user);
typedef void (*bento_ipc_wifi_status_cb_t)(const struct bento_wifi_status_msg *st,
					   void *user);

void bento_ipc_set_wifi_cmd_cb(bento_ipc_wifi_cmd_cb_t cb, void *user);    /* CM33 */
void bento_ipc_set_wifi_scan_cb(bento_ipc_wifi_scan_cb_t cb, void *user);  /* CM55 */
void bento_ipc_set_wifi_status_cb(bento_ipc_wifi_status_cb_t cb, void *user);/* CM55 */

#ifdef __cplusplus
}
#endif

#endif /* BENTO_IPC_WIFI_H_ */
