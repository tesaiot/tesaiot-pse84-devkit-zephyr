/* SPDX-License-Identifier: Apache-2.0 */

#ifndef HORIZON_DRAW_H
#define HORIZON_DRAW_H
#include <stdint.h>
#define HORIZON_SIZE 344
void horizon_draw(uint16_t *pixels, float bank_deg, float pitch_deg);
#endif
