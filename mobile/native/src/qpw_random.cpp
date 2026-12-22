// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

// randombytes() for the signature code, backed by the operating system's
// random source. The node's own version pulls in its whole random subsystem,
// which the wallet library does not need. A failure aborts: a signature made
// with predictable randomness must never leave the device.

#include <pq/randombytes.h>

#include <cstdlib>

// arc4random_buf is the system's cryptographic generator on Apple platforms
// and on Android (where getrandom() is missing before API level 28).
#if defined(__APPLE__) || defined(__ANDROID__)
#include <stdlib.h>
#elif defined(__linux__)
#include <cerrno>
#include <sys/random.h>
#else
#error "No random source configured for this platform"
#endif

int randombytes(uint8_t* buf, size_t n)
{
#if defined(__APPLE__) || defined(__ANDROID__)
    arc4random_buf(buf, n);
#else
    size_t done = 0;
    while (done < n) {
        const ssize_t r = getrandom(buf + done, n - done, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            std::abort();
        }
        done += static_cast<size_t>(r);
    }
#endif
    return 0;
}
