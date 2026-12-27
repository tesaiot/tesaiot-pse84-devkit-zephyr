/*
 * Copyright (c) 2025-2026 Wiroon Sriborrirux
 * SPDX-License-Identifier: Apache-2.0
 *
 * One certificate typed into the shell: did all of it arrive?
 */
#ifndef CE_PEM_H_
#define CE_PEM_H_

#include <stdbool.h>

#define CE_PEM_BEGIN "-----BEGIN CERTIFICATE-----"
#define CE_PEM_END   "-----END CERTIFICATE-----"

/*
 * True when the text between the two marks is base64 of one DER object of
 * exactly the length that the object states. This finds a paste with missing
 * characters. It says nothing about trust; TLS judges that.
 */
bool ce_pem_whole(const char *pem);

#endif /* CE_PEM_H_ */
