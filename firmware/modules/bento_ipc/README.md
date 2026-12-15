# bento_ipc — CM33 <-> CM55 status channel (v1)

Thin sensor-status feed between the CM33-NS system core and the CM55
experience core on PSOC Edge E84 (`kit_pse84_ai`).

## Transport decision

The PSE84 SoC devicetree exposes `infineon,ipc` nodes (`ipc0@422a0000`,
`ipc1@441d0000` — secure aliases `0x522a0000` / `0x541d0000`), but the
Zephyr tree at the pinned revision contains **no driver, no binding and no
in-tree user** for that compatible (checked `drivers/mbox`, `drivers/ipm`,
`dts/bindings`, `soc/infineon`). There is therefore no mbox to hang
`ipc_service`/`icmsg` on.

v1 uses a **polled shared-SRAM SPSC ring** instead. The consumer is a
10 Hz status feed, so polling latency is irrelevant.

## Shared-memory windows

`kit_pse84_ai_memory_map.dtsi` reserves one 4 KB SRAM0 window per core,
present in the DTS of **all three** targets (m33, m33/ns, m55):

| DT label                 | Address      | Size | Direction (this module)  |
|--------------------------|--------------|------|--------------------------|
| `m33_allocatable_shared` | `0x240fe000` | 4 KB | CM33 TX  ->  CM55 RX     |
| `m55_allocatable_shared` | `0x240ff000` | 4 KB | CM55 TX  ->  CM33 RX     |

Addresses are taken from the devicetree via
`DT_REG_ADDR(DT_NODELABEL(...))`, never hardcoded, so each build sees the
correct per-core view. Both are `reserved-memory` children and excluded
from the kernel heap/data regions by the board files.

(The additional `m33s_allocatable_shared` window at `0x340fd000` is the
secure-alias window and is not used by this module.)

**Reserved prefix**: the Infineon PDL/BSP links a `.cy_sharedmem` block
at the very start of the CM33 window (`__public_ram_start__` =
0x240fe000, verified in the map files): 12 B (`cy_ipc_sema`) on the
plain m33 build, 156 B (`srf_default_pool_memory` + `cybsp_ipc_sema` +
`cy_ipc_sema`) on the m33/ns TF-M build. The ring therefore starts at
window base + `CONFIG_BENTO_IPC_SHMEM_RESERVE` (default 512) in **both**
windows; the value must match on both cores.

## Ring layout (per window)

```
struct bento_ring_hdr {           /* 32 bytes */
    u32 magic;      /* "BRNG" = 0x474E5242, written last on init */
    u32 head;       /* writer-owned */
    u32 tail;       /* reader-owned */
    u32 slot_size;  /* ROUND_UP(BENTO_IPC_MSG_WIRE_SIZE, 4) */
    u32 nslots;
    u32 reserved[3];
};
u8 slots[nslots][slot_size];
```

Single-producer / single-consumer: the writer only advances `head`, the
reader only advances `tail`; `__DMB()` orders payload vs. index updates
and `sys_cache_data_*_range()` handles the CM55 dcache (no-ops on CM33).
Writer drops the snapshot (`-ENOSPC`, counted in stats) when full.

## Wire format (little-endian, packed)

```
u32 magic  = "BNTO" (0x4F544E42 as LE u32)
u16 ver    = 1
u16 seq    (assigned by transport, monotonically increasing)
u32 uptime_ms
struct { u8 id; u8 flags; float v[3]; } sensors[4]   /* 14 B each */
u32 crc32  (IEEE reflected, over all preceding bytes)
```

Total: 70 bytes. Sensor ids: 1=accel (m/s^2), 2=gyro (rad/s),
3=pressure (kPa, degC), 4=env (degC, %RH). Flags: bit0 PRESENT,
bit1 VALID.

## API

```c
int bento_ipc_init(void);                              /* idempotent; SYS_INIT'd */
int bento_ipc_tx_snapshot(struct bento_status_msg *m); /* fills magic/ver/seq */
int bento_ipc_rx_poll(bento_ipc_rx_cb_t cb, void *user);
```

The same sources build on either core (`CONFIG_BENTO_IPC=y`); the core is
detected via `CONFIG_CPU_CORTEX_M55` and TX/RX windows swap accordingly.
The CM55-side receiver simply calls `bento_ipc_rx_poll()` from its UI
tick.

Shell: `bento ipc` prints window addresses and TX/RX counters (requires
the application to register the `bento` root command, see
`app_cm33_ns/src/main.c`).

Protocol code (`src/bento_ipc_proto.c`) is OS-free and unit-tested on the
twister `unit_testing` platform: `west twister -T firmware/tests --platform unit_testing`.
