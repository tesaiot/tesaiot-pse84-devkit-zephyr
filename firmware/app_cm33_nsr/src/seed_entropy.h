/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * Board check of the random source behind the entropy device.
 */
#ifndef SEED_ENTROPY_H_
#define SEED_ENTROPY_H_

#include <stdint.h>

#include <bento_ipc/bento_ipc_seed.h>

#define SEED_CHECK_BLOCKS 16

struct seed_entropy_check {
	uint32_t answered; /* blocks that came                       */
	uint32_t repeated; /* blocks equal to an earlier one         */
	uint32_t dead;     /* blocks whose bytes are all equal       */
	uint32_t ones;     /* bits that are 1                        */
	uint32_t mark;     /* CRC32 of all blocks, to compare resets */
};

/*
 * Asks the CM55 for SEED_CHECK_BLOCKS blocks, the way seeds are asked for, and
 * throws them away: none of them reaches the generator that TLS uses. Takes
 * some seconds. Returns 0, or -EIO when the source does not pass.
 */
int seed_entropy_check(struct seed_entropy_check *c);

#endif /* SEED_ENTROPY_H_ */
