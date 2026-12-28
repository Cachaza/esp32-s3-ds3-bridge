// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "pad.h"

// Transport functions run on the application task. USB attaches on first input.
bool connect_pad(void);
bool read_pad(pad_t *pad, bool *updated);
void stop_pad(void);
