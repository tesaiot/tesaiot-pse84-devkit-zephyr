#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from common.encrypted_files.log_verifier import CHACHA20_POLY1305, main


if __name__ == "__main__":
    sys.exit(main(CHACHA20_POLY1305))
