/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#pragma once

struct ssl_ctx_st;

namespace Summit {
void enableWindowsRootUpdates(ssl_ctx_st*);
}
