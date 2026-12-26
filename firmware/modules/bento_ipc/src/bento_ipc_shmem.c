/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * BENTO IPC — polled shared-SRAM ring transport.
 *
 * Two unidirectional SPSC rings in the board's reserved 4 KB
 * shared-memory windows (see kit_pse84_ai_memory_map.dtsi):
 *   - m33_allocatable_shared @ 0x240fe000 : CM33 -> CM55
 *   - m55_allocatable_shared @ 0x240ff000 : CM55 -> CM33
 *
 * Writer owns head + ring header, reader owns tail. No IRQ/mailbox:
 * the reader polls (10 Hz status feed — latency is irrelevant).
 */

#include <stddef.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/devicetree.h>
#include <zephyr/logging/log.h>
#include <zephyr/cache.h>
#include <zephyr/sys/util.h>
#ifdef CONFIG_SHELL
#include <zephyr/shell/shell.h>
#endif

#include <bento_ipc/bento_ipc.h>
#include <bento_ipc/bento_ipc_wifi.h>
#ifdef CONFIG_BENTO_IPC_SEED
#include <bento_ipc/bento_ipc_seed.h>
#include <bento_ipc/bento_seed_rng.h>
#endif

#ifdef CONFIG_ARCH_POSIX /* tests: both cores in one process */
#include <zephyr/sys/barrier.h>
#define __DMB() barrier_dmem_fence_full()
#endif

LOG_MODULE_REGISTER(bento_ipc, CONFIG_BENTO_IPC_LOG_LEVEL);

#define BENTO_RING_MAGIC 0x474E5242u /* "BRNG" */

/*
 * Cortex-M55 D-cache line. head and tail MUST NOT share one: each core
 * writes back whole lines, so a shared line makes the reader's tail
 * write-back also restore its stale snapshot of head (and vice versa),
 * silently rewinding the peer's index and overwriting unread slots.
 * Each index therefore owns a full line and each core only ever cleans
 * the line it writes.
 */
#define BENTO_CACHE_LINE 32U

struct bento_ring_hdr {
	/* line 0 - writer-owned (formatted once by the writer at init) */
	volatile uint32_t magic;
	volatile uint32_t head;      /* writer-owned: next slot to write   */
	volatile uint32_t slot_size;
	volatile uint32_t nslots;
	uint32_t reserved[4];

	/* line 1 - reader-owned */
	volatile uint32_t tail;      /* reader-owned: next slot to consume */
	uint32_t tail_pad[7];
};

BUILD_ASSERT(offsetof(struct bento_ring_hdr, tail) == BENTO_CACHE_LINE,
	     "tail must start its own cache line (no false sharing with head)");
BUILD_ASSERT(sizeof(struct bento_ring_hdr) == (2U * BENTO_CACHE_LINE),
	     "ring header must be exactly two cache lines");

/*
 * One ring, two message kinds: the slot must hold the larger wire format
 * (the net-event message). Both cores derive this identically.
 */
#define BENTO_SLOT_SIZE \
	ROUND_UP(MAX(BENTO_IPC_MSG_WIRE_SIZE, BENTO_IPC_NET_MSG_WIRE_SIZE), 4)

/*
 * The WiFi command/scan/status kinds ride the same slot as the sensor and
 * net-event kinds. They are deliberately sized to fit the existing slot so
 * BENTO_SLOT_SIZE (and therefore the ring geometry the two cores already
 * agree on) is UNCHANGED. If a future WiFi message outgrows the slot this
 * assert fails loudly instead of silently corrupting the sensor/net rings.
 */
BUILD_ASSERT(BENTO_IPC_WIFI_CMD_WIRE_SIZE <= BENTO_SLOT_SIZE,
	     "wifi cmd msg must fit the existing ring slot");
BUILD_ASSERT(BENTO_IPC_WIFI_SCAN_WIRE_SIZE <= BENTO_SLOT_SIZE,
	     "wifi scan chunk must fit the existing ring slot");
BUILD_ASSERT(BENTO_IPC_WIFI_STAT_WIRE_SIZE <= BENTO_SLOT_SIZE,
	     "wifi status msg must fit the existing ring slot");
#ifdef CONFIG_BENTO_IPC_SEED
BUILD_ASSERT(BENTO_IPC_SEED_WIRE_SIZE <= BENTO_SLOT_SIZE,
	     "seed msg must fit the existing ring slot");
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(m33_allocatable_shared)) && \
	DT_NODE_EXISTS(DT_NODELABEL(m55_allocatable_shared))
#define BENTO_IPC_HAVE_SHMEM 1

/*
 * The first CONFIG_BENTO_IPC_SHMEM_RESERVE bytes of each window are left
 * untouched: hal_infineon links .cy_sharedmem (cy_ipc_sema) at the start
 * of the CM33 window, and the reserve is applied to both windows so the
 * layout is symmetric across cores.
 */
#define SHMEM_RESERVE CONFIG_BENTO_IPC_SHMEM_RESERVE

#if defined(CONFIG_CPU_CORTEX_M55)
#define TX_BASE (DT_REG_ADDR(DT_NODELABEL(m55_allocatable_shared)) + SHMEM_RESERVE)
#define TX_SIZE (DT_REG_SIZE(DT_NODELABEL(m55_allocatable_shared)) - SHMEM_RESERVE)
#define RX_BASE (DT_REG_ADDR(DT_NODELABEL(m33_allocatable_shared)) + SHMEM_RESERVE)
#define RX_SIZE (DT_REG_SIZE(DT_NODELABEL(m33_allocatable_shared)) - SHMEM_RESERVE)
#else /* CM33 (S or NS) */
#define TX_BASE (DT_REG_ADDR(DT_NODELABEL(m33_allocatable_shared)) + SHMEM_RESERVE)
#define TX_SIZE (DT_REG_SIZE(DT_NODELABEL(m33_allocatable_shared)) - SHMEM_RESERVE)
#define RX_BASE (DT_REG_ADDR(DT_NODELABEL(m55_allocatable_shared)) + SHMEM_RESERVE)
#define RX_SIZE (DT_REG_SIZE(DT_NODELABEL(m55_allocatable_shared)) - SHMEM_RESERVE)
#endif

BUILD_ASSERT(SHMEM_RESERVE >= 0 && (SHMEM_RESERVE % 4) == 0,
	     "shmem reserve must be a non-negative multiple of 4");

/* Line ownership only holds if each header starts on a cache-line boundary. */
BUILD_ASSERT((TX_BASE % BENTO_CACHE_LINE) == 0 && (RX_BASE % BENTO_CACHE_LINE) == 0,
	     "ring headers must be cache-line aligned (check shmem reserve/window base)");

#else
#define BENTO_IPC_HAVE_SHMEM 0
#endif

static struct bento_ipc_stats stats;
static uint16_t tx_seq;
static bool initialized;

static bento_ipc_net_cb_t net_cb;
static void *net_cb_user;

/* WiFi channel receive callbacks (additive; independent of net_cb above). */
static bento_ipc_wifi_cmd_cb_t    wifi_cmd_cb;
static void                      *wifi_cmd_cb_user;
static bento_ipc_wifi_scan_cb_t   wifi_scan_cb;
static void                      *wifi_scan_cb_user;
static bento_ipc_wifi_status_cb_t wifi_status_cb;
static void                      *wifi_status_cb_user;

#ifdef CONFIG_BENTO_IPC_SEED
static bento_ipc_seed_cb_t seed_cb;

void bento_ipc_set_seed_cb(bento_ipc_seed_cb_t cb)
{
	seed_cb = cb;
}
#endif

/*
 * The ring has one writer: this core. Without seeds that is one thread on the
 * CM55; the seed messages add a second one, so senders take turns.
 */
#ifdef CONFIG_BENTO_IPC_SEED
static K_MUTEX_DEFINE(tx_mutex);
#define TX_LOCK()   k_mutex_lock(&tx_mutex, K_FOREVER)
#define TX_UNLOCK() k_mutex_unlock(&tx_mutex)
#else
#define TX_LOCK()
#define TX_UNLOCK()
#endif

void bento_ipc_set_net_cb(bento_ipc_net_cb_t cb, void *user)
{
	net_cb = cb;
	net_cb_user = user;
}

void bento_ipc_set_wifi_cmd_cb(bento_ipc_wifi_cmd_cb_t cb, void *user)
{
	wifi_cmd_cb = cb;
	wifi_cmd_cb_user = user;
}

void bento_ipc_set_wifi_scan_cb(bento_ipc_wifi_scan_cb_t cb, void *user)
{
	wifi_scan_cb = cb;
	wifi_scan_cb_user = user;
}

void bento_ipc_set_wifi_status_cb(bento_ipc_wifi_status_cb_t cb, void *user)
{
	wifi_status_cb = cb;
	wifi_status_cb_user = user;
}

void bento_ipc_get_stats(struct bento_ipc_stats *out)
{
	if (out != NULL) {
		*out = stats;
		out->last_seq = tx_seq;
	}
}

#if BENTO_IPC_HAVE_SHMEM

static inline struct bento_ring_hdr *tx_hdr(void)
{
	return (struct bento_ring_hdr *)(uintptr_t)TX_BASE;
}

static inline struct bento_ring_hdr *rx_hdr(void)
{
	return (struct bento_ring_hdr *)(uintptr_t)RX_BASE;
}

static inline uint8_t *ring_slot(struct bento_ring_hdr *h, uint32_t idx)
{
	return (uint8_t *)h + sizeof(*h) + (idx * h->slot_size);
}

static inline void cache_flush(void *addr, size_t len)
{
#ifdef CONFIG_DCACHE
	sys_cache_data_flush_range(addr, len);
#else
	ARG_UNUSED(addr);
	ARG_UNUSED(len);
#endif
}

static inline void cache_invd(void *addr, size_t len)
{
#ifdef CONFIG_DCACHE
	sys_cache_data_invd_range(addr, len);
#else
	ARG_UNUSED(addr);
	ARG_UNUSED(len);
#endif
}

/*
 * Line-scoped header maintenance. A core cleans only the line holding the
 * index it owns and invalidates only the line holding the peer's index -
 * never the whole header, which would write back a stale copy of the
 * peer's line.
 */
static inline void hdr_flush_head_line(struct bento_ring_hdr *h)
{
	cache_flush((void *)h, BENTO_CACHE_LINE);
}

static inline void hdr_flush_tail_line(struct bento_ring_hdr *h)
{
	cache_flush((void *)&h->tail, BENTO_CACHE_LINE);
}

static inline void hdr_invd_head_line(struct bento_ring_hdr *h)
{
	cache_invd((void *)h, BENTO_CACHE_LINE);
}

static inline void hdr_invd_tail_line(struct bento_ring_hdr *h)
{
	cache_invd((void *)&h->tail, BENTO_CACHE_LINE);
}

int bento_ipc_init(void)
{
	if (initialized) {
		return 0;
	}

	struct bento_ring_hdr *h = tx_hdr();
	uint32_t nslots = (TX_SIZE - sizeof(*h)) / BENTO_SLOT_SIZE;

	/*
	 * Formatting order matters: magic is cleared first and published
	 * last, so a reader that is already polling bails out on the magic
	 * check and never writes tail while the writer is formatting it.
	 */
	h->magic = 0;
	hdr_flush_head_line(h);

	h->head = 0;
	h->slot_size = BENTO_SLOT_SIZE;
	h->nslots = nslots;
	h->reserved[0] = 0;
	h->reserved[1] = 0;
	h->reserved[2] = 0;
	h->reserved[3] = 0;
	h->tail = 0;
	hdr_flush_tail_line(h);

	__DMB();
	h->magic = BENTO_RING_MAGIC;
	hdr_flush_head_line(h);

	initialized = true;
	LOG_INF("IPC TX ring @%p: %u slots x %u B (window %u B)",
		(void *)h, nslots, (unsigned int)BENTO_SLOT_SIZE, (unsigned int)TX_SIZE);
	LOG_INF("IPC RX window @0x%08x", (unsigned int)RX_BASE);

	return 0;
}

int bento_ipc_tx_snapshot(struct bento_status_msg *msg)
{
	if (!initialized) {
		int ret = bento_ipc_init();

		if (ret != 0) {
			return ret;
		}
	}

	struct bento_ring_hdr *h = tx_hdr();

	TX_LOCK();

	/* reader may have advanced tail; head is ours and stays cached */
	hdr_invd_tail_line(h);

	uint32_t head = h->head;
	uint32_t next = (head + 1U) % h->nslots;

	if (next == h->tail) {
		stats.tx_dropped++;
		TX_UNLOCK();
		return -ENOSPC;
	}

	msg->magic = BENTO_IPC_MAGIC;
	msg->ver = BENTO_IPC_VERSION;
	msg->seq = ++tx_seq;

	uint8_t *slot = ring_slot(h, head);

	if (bento_ipc_encode(msg, slot, BENTO_SLOT_SIZE) == 0) {
		TX_UNLOCK();
		return -EINVAL;
	}
	cache_flush(slot, BENTO_SLOT_SIZE);

	/* publish the slot before the index that advertises it */
	__DMB();
	h->head = next;
	hdr_flush_head_line(h);

	stats.tx_ok++;
	TX_UNLOCK();
	return 0;
}

int bento_ipc_send_net_event(const char *json)
{
	if (!initialized) {
		int ret = bento_ipc_init();

		if (ret != 0) {
			return ret;
		}
	}

	struct bento_ring_hdr *h = tx_hdr();

	TX_LOCK();

	hdr_invd_tail_line(h);

	uint32_t head = h->head;
	uint32_t next = (head + 1U) % h->nslots;

	if (next == h->tail) {
		stats.tx_dropped++;
		TX_UNLOCK();
		return -ENOSPC;
	}

	struct bento_net_event_msg msg = {
		.magic = BENTO_IPC_NET_MAGIC,
		.ver = BENTO_IPC_VERSION,
		.seq = ++tx_seq,
	};
	size_t n = (json != NULL) ? strnlen(json, BENTO_IPC_NET_JSON_MAX - 1) : 0;

	if (n > 0) {
		memcpy(msg.json, json, n);
	}
	msg.json[n] = '\0';
	msg.len = (uint16_t)n;

	uint8_t *slot = ring_slot(h, head);

	if (bento_ipc_net_encode(&msg, slot, BENTO_SLOT_SIZE) == 0) {
		TX_UNLOCK();
		return -EINVAL;
	}
	cache_flush(slot, BENTO_SLOT_SIZE);

	/* publish the slot before the index that advertises it */
	__DMB();
	h->head = next;
	hdr_flush_head_line(h);

	stats.tx_ok++;
	TX_UNLOCK();
	return 0;
}

/*
 * Push one already-serialized (magic..CRC) wire frame into the TX ring.
 * Shared by all WiFi kinds; identical ring mechanics to the sensor/net
 * senders above. `wire_len` bytes are copied; the rest of the slot is
 * flushed as-is (never read by the peer).
 */
static int tx_push_wire(const uint8_t *wire, size_t wire_len)
{
	struct bento_ring_hdr *h = tx_hdr();

	TX_LOCK();

	hdr_invd_tail_line(h);

	uint32_t head = h->head;
	uint32_t next = (head + 1U) % h->nslots;

	if (next == h->tail) {
		stats.tx_dropped++;
		TX_UNLOCK();
		return -ENOSPC;
	}

	uint8_t *slot = ring_slot(h, head);

	memcpy(slot, wire, wire_len);
	cache_flush(slot, BENTO_SLOT_SIZE);

	__DMB();
	h->head = next;
	hdr_flush_head_line(h);

	stats.tx_ok++;
	TX_UNLOCK();
	return 0;
}

int bento_ipc_send_wifi_cmd(const struct bento_wifi_cmd_msg *cmd)
{
	if (cmd == NULL) {
		return -EINVAL;
	}
	if (!initialized) {
		int ret = bento_ipc_init();

		if (ret != 0) {
			return ret;
		}
	}

	struct bento_wifi_cmd_msg msg = *cmd;
	uint8_t wire[BENTO_SLOT_SIZE];

	msg.magic = BENTO_IPC_WIFI_CMD_MAGIC;
	msg.ver = BENTO_IPC_VERSION;
	msg.seq = ++tx_seq;

	if (bento_ipc_wifi_cmd_encode(&msg, wire, sizeof(wire)) == 0) {
		return -EINVAL;
	}
	return tx_push_wire(wire, BENTO_IPC_WIFI_CMD_WIRE_SIZE);
}

int bento_ipc_send_wifi_scan_cmd(void)
{
	struct bento_wifi_cmd_msg cmd = { .cmd = BENTO_WIFI_CMD_SCAN };

	return bento_ipc_send_wifi_cmd(&cmd);
}

int bento_ipc_send_wifi_connect(const char *ssid, const char *psk)
{
	struct bento_wifi_cmd_msg cmd = { .cmd = BENTO_WIFI_CMD_CONNECT };

	size_t sn = (ssid != NULL) ? strnlen(ssid, WIFI_SSID_MAX_LEN - 1) : 0;
	size_t pn = (psk != NULL) ? strnlen(psk, WIFI_PASSWORD_MAX_LEN - 1) : 0;

	if (sn > 0) {
		memcpy(cmd.ssid, ssid, sn);
	}
	cmd.ssid[sn] = '\0';
	cmd.ssid_len = (uint8_t)sn;

	if (pn > 0) {
		memcpy(cmd.psk, psk, pn);
	}
	cmd.psk[pn] = '\0';
	cmd.psk_len = (uint8_t)pn;

	return bento_ipc_send_wifi_cmd(&cmd);
}

int bento_ipc_send_wifi_disconnect(void)
{
	struct bento_wifi_cmd_msg cmd = { .cmd = BENTO_WIFI_CMD_DISCONNECT };

	return bento_ipc_send_wifi_cmd(&cmd);
}

int bento_ipc_send_wifi_scan(const ipc_wifi_scan_t *scan)
{
	if (scan == NULL) {
		return -EINVAL;
	}
	if (!initialized) {
		int ret = bento_ipc_init();

		if (ret != 0) {
			return ret;
		}
	}

	uint8_t total = (scan->count <= WIFI_SCAN_MAX_NETWORKS)
				? scan->count
				: WIFI_SCAN_MAX_NETWORKS;
	uint8_t nchunks = (total + BENTO_IPC_WIFI_NETS_PER_MSG - 1U) /
			  BENTO_IPC_WIFI_NETS_PER_MSG;

	if (nchunks == 0) {
		nchunks = 1; /* empty result: one chunk with n=0 clears the UI */
	}

	/* Advance the generation; keep it in 1..255 (0 means "no scan"). */
	static uint8_t wifi_scan_gen;

	if (++wifi_scan_gen == 0) {
		wifi_scan_gen = 1;
	}

	for (uint8_t c = 0; c < nchunks; c++) {
		struct bento_wifi_scan_msg msg = {
			.magic = BENTO_IPC_WIFI_SCAN_MAGIC,
			.ver = BENTO_IPC_VERSION,
			.seq = ++tx_seq,
			.scan_id = wifi_scan_gen,
			.total = total,
			.chunk_idx = c,
			.nchunks = nchunks,
			.connected_idx = scan->connected_idx,
			.base_idx = (uint8_t)(c * BENTO_IPC_WIFI_NETS_PER_MSG),
		};
		uint8_t remaining = (uint8_t)(total - msg.base_idx);
		uint8_t n = (remaining < BENTO_IPC_WIFI_NETS_PER_MSG)
				    ? remaining
				    : BENTO_IPC_WIFI_NETS_PER_MSG;

		msg.n = n;
		for (uint8_t i = 0; i < n; i++) {
			msg.nets[i] = scan->networks[msg.base_idx + i];
		}

		uint8_t wire[BENTO_SLOT_SIZE];

		if (bento_ipc_wifi_scan_encode(&msg, wire, sizeof(wire)) == 0) {
			return -EINVAL;
		}

		int ret = tx_push_wire(wire, BENTO_IPC_WIFI_SCAN_WIRE_SIZE);

		if (ret != 0) {
			return ret; /* ring full mid-scan; superseded next scan */
		}
	}

	return 0;
}

int bento_ipc_send_wifi_status(const struct bento_wifi_status_msg *st)
{
	if (st == NULL) {
		return -EINVAL;
	}
	if (!initialized) {
		int ret = bento_ipc_init();

		if (ret != 0) {
			return ret;
		}
	}

	struct bento_wifi_status_msg msg = *st;
	uint8_t wire[BENTO_SLOT_SIZE];

	msg.magic = BENTO_IPC_WIFI_STAT_MAGIC;
	msg.ver = BENTO_IPC_VERSION;
	msg.seq = ++tx_seq;

	if (bento_ipc_wifi_status_encode(&msg, wire, sizeof(wire)) == 0) {
		return -EINVAL;
	}
	return tx_push_wire(wire, BENTO_IPC_WIFI_STAT_WIRE_SIZE);
}

#ifdef CONFIG_BENTO_IPC_SEED
int bento_ipc_send_seed(uint32_t kind, uint32_t nonce, const uint8_t *seed)
{
	if (!initialized) {
		int ret = bento_ipc_init();

		if (ret != 0) {
			return ret;
		}
	}

	struct bento_seed_msg msg = {
		.magic = BENTO_IPC_SEED_MAGIC,
		.ver = BENTO_IPC_VERSION,
		.seq = ++tx_seq,
		.nonce = nonce,
		.kind = kind,
	};
	uint8_t wire[BENTO_IPC_SEED_WIRE_SIZE];

	if (seed != NULL) {
		memcpy(msg.seed, seed, sizeof(msg.seed));
	}
	(void)bento_ipc_seed_encode(&msg, wire, sizeof(wire));

	int ret = tx_push_wire(wire, sizeof(wire));

	bento_seed_wipe(&msg, sizeof(msg));
	bento_seed_wipe(wire, sizeof(wire));
	return ret;
}
#endif

int bento_ipc_rx_poll(bento_ipc_rx_cb_t cb, void *user)
{
	struct bento_ring_hdr *h = rx_hdr();
	int delivered = 0;

	/* writer's line carries magic/head/geometry; tail is ours */
	hdr_invd_head_line(h);

	if (h->magic != BENTO_RING_MAGIC || h->slot_size == 0 ||
	    h->slot_size < BENTO_IPC_MSG_WIRE_SIZE ||
	    h->nslots == 0 ||
	    (sizeof(*h) + (size_t)h->slot_size * h->nslots) > RX_SIZE) {
		return 0; /* peer not up yet (or garbage header) */
	}

	uint32_t tail = h->tail;
	uint32_t head = h->head;

	/* acquire: no slot read may be hoisted above the head load */
	__DMB();

	if (tail >= h->nslots) {
		/* corrupted reader state; resync to head */
		tail = head;
	}

	while (tail != head && delivered < (int)h->nslots) {
		uint8_t *slot = ring_slot(h, tail);
		uint32_t slot_magic;

		cache_invd(slot, h->slot_size);
		memcpy(&slot_magic, slot, sizeof(slot_magic));

		if (slot_magic == BENTO_IPC_NET_MAGIC) {
			struct bento_net_event_msg nmsg;

			if (bento_ipc_net_decode(slot, BENTO_IPC_NET_MSG_WIRE_SIZE,
						 &nmsg) == 0) {
				stats.rx_ok++;
				if (net_cb != NULL) {
					net_cb(nmsg.json, net_cb_user);
				}
				delivered++;
			} else {
				stats.rx_crc_err++;
			}
		} else if (slot_magic == BENTO_IPC_WIFI_CMD_MAGIC) {
			struct bento_wifi_cmd_msg cmsg;

			if (bento_ipc_wifi_cmd_decode(slot,
						      BENTO_IPC_WIFI_CMD_WIRE_SIZE,
						      &cmsg) == 0) {
				stats.rx_ok++;
				if (wifi_cmd_cb != NULL) {
					wifi_cmd_cb(&cmsg, wifi_cmd_cb_user);
				}
				delivered++;
			} else {
				stats.rx_crc_err++;
			}
		} else if (slot_magic == BENTO_IPC_WIFI_SCAN_MAGIC) {
			struct bento_wifi_scan_msg smsg;

			if (bento_ipc_wifi_scan_decode(slot,
						       BENTO_IPC_WIFI_SCAN_WIRE_SIZE,
						       &smsg) == 0) {
				stats.rx_ok++;
				if (wifi_scan_cb != NULL) {
					wifi_scan_cb(&smsg, wifi_scan_cb_user);
				}
				delivered++;
			} else {
				stats.rx_crc_err++;
			}
		} else if (slot_magic == BENTO_IPC_WIFI_STAT_MAGIC) {
			struct bento_wifi_status_msg tmsg;

			if (bento_ipc_wifi_status_decode(slot,
							 BENTO_IPC_WIFI_STAT_WIRE_SIZE,
							 &tmsg) == 0) {
				stats.rx_ok++;
				if (wifi_status_cb != NULL) {
					wifi_status_cb(&tmsg, wifi_status_cb_user);
				}
				delivered++;
			} else {
				stats.rx_crc_err++;
			}
#ifdef CONFIG_BENTO_IPC_SEED
		} else if (slot_magic == BENTO_IPC_SEED_MAGIC) {
			struct bento_seed_msg dmsg;

			if (bento_ipc_seed_decode(slot, BENTO_IPC_SEED_WIRE_SIZE,
						  &dmsg) == 0) {
				stats.rx_ok++;
				if (seed_cb != NULL) {
					seed_cb(&dmsg);
				}
				delivered++;
			} else {
				stats.rx_crc_err++;
			}
			/* A seed is used once: leave no copy in the ring. */
			bento_seed_wipe(&dmsg, sizeof(dmsg));
			bento_seed_wipe(slot, BENTO_IPC_SEED_WIRE_SIZE);
			cache_flush(slot, h->slot_size);
#endif
		} else {
			struct bento_status_msg msg;

			if (bento_ipc_decode(slot, BENTO_IPC_MSG_WIRE_SIZE,
					     &msg) == 0) {
				stats.rx_ok++;
				if (cb != NULL) {
					cb(&msg, user);
				}
				delivered++;
			} else {
				stats.rx_crc_err++;
			}
		}

		tail = (tail + 1U) % h->nslots;
	}

	/* release the consumed slots before advertising the new tail */
	__DMB();
	h->tail = tail;
	hdr_flush_tail_line(h);

	return delivered;
}

#else /* !BENTO_IPC_HAVE_SHMEM */

int bento_ipc_init(void)
{
	LOG_WRN("no shared-memory window in devicetree; IPC disabled");
	return -ENODEV;
}

int bento_ipc_tx_snapshot(struct bento_status_msg *msg)
{
	ARG_UNUSED(msg);
	return -ENODEV;
}

int bento_ipc_send_net_event(const char *json)
{
	ARG_UNUSED(json);
	return -ENODEV;
}

int bento_ipc_send_wifi_cmd(const struct bento_wifi_cmd_msg *cmd)
{
	ARG_UNUSED(cmd);
	return -ENODEV;
}

int bento_ipc_send_wifi_scan_cmd(void)
{
	return -ENODEV;
}

int bento_ipc_send_wifi_connect(const char *ssid, const char *psk)
{
	ARG_UNUSED(ssid);
	ARG_UNUSED(psk);
	return -ENODEV;
}

int bento_ipc_send_wifi_disconnect(void)
{
	return -ENODEV;
}

int bento_ipc_send_wifi_scan(const ipc_wifi_scan_t *scan)
{
	ARG_UNUSED(scan);
	return -ENODEV;
}

int bento_ipc_send_wifi_status(const struct bento_wifi_status_msg *st)
{
	ARG_UNUSED(st);
	return -ENODEV;
}

int bento_ipc_rx_poll(bento_ipc_rx_cb_t cb, void *user)
{
	ARG_UNUSED(cb);
	ARG_UNUSED(user);
	return -ENODEV;
}

#ifdef CONFIG_BENTO_IPC_SEED
int bento_ipc_send_seed(uint32_t kind, uint32_t nonce, const uint8_t *seed)
{
	ARG_UNUSED(kind);
	ARG_UNUSED(nonce);
	ARG_UNUSED(seed);
	return -ENODEV;
}
#endif

#endif /* BENTO_IPC_HAVE_SHMEM */

static int bento_ipc_sys_init(void)
{
	(void)bento_ipc_init();
	return 0;
}

SYS_INIT(bento_ipc_sys_init, APPLICATION, 90);

#ifdef CONFIG_SHELL

static int cmd_bento_ipc(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	struct bento_ipc_stats s;

	bento_ipc_get_stats(&s);
	shell_print(sh, "bento_ipc: %s", initialized ? "up" : "down");
#if BENTO_IPC_HAVE_SHMEM
	shell_print(sh, "  tx window: 0x%08x (%u B)  rx window: 0x%08x (%u B)",
		    (unsigned int)TX_BASE, (unsigned int)TX_SIZE,
		    (unsigned int)RX_BASE, (unsigned int)RX_SIZE);
#endif
	shell_print(sh, "  tx_ok=%u tx_dropped=%u rx_ok=%u rx_crc_err=%u last_seq=%u",
		    s.tx_ok, s.tx_dropped, s.rx_ok, s.rx_crc_err, s.last_seq);
	return 0;
}

SHELL_SUBCMD_ADD((bento), ipc, NULL, "IPC status-channel state", cmd_bento_ipc, 1, 0);

#endif /* CONFIG_SHELL */
