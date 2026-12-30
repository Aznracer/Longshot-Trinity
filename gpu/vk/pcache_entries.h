// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// pcache_entries.h: the entries of the pipeline cache's file stay in the file until the driver is asked for them.
//
// (Longshot Trinity v2.0.0) vkCreatePipelineCache copies all of its initial data: 270 MB of longshot_vk_pipelines.bin after a preparation, on the heap for the whole session, of
// which a 22 minute session through 14 places asked for 75 MB. The console's driver can leave them where they are (ps5/mesa-patches/0008-kept-once.patch, vk_pipeline_cache_file): while
// the cache is made it asks at() for each entry's place in the file, and calls read() when a pipeline wants it, once an entry. A place is the offset and a mark of the bytes: whatever became of
// the file meanwhile, an entry that is not what it was is a miss, and its pipeline is compiled.
//
// The file is held by a descriptor of its own: a save writes another file and moves it over the name, and this one's bytes stay as long as it is open.
// Nothing of Vulkan here: tests/pcache_entries_test.cpp.
#pragma once
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <utility>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace pcache_entries {
/// 32 bits of the bytes, never 0
inline uint32_t mark_of(const void* data, size_t n) {
    constexpr uint64_t k = 0x9E3779B97F4A7C15;
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = (n + 1) * k, w;
    for (; n >= 8; n -= 8, p += 8) std::memcpy(&w, p, 8), h = (h ^ w) * k, h ^= h >> 32;
    w = 0;
    if (n) std::memcpy(&w, p, n), h = (h ^ w) * k, h ^= h >> 32;
    const uint32_t mark = (uint32_t)(h * k >> 32);
    return mark ? mark : 1;
}

class File {
public:
    ~File() {
        if (fd_ >= 0) ::close(fd_);
    }
    /// The cache made next, on this thread, has data as its initial data, which is a view of the file at path: its entries stay there. false: they are copied
    /// as always (errno: why; 0: there is a file already). The file is opened anew: the console did not give a second descriptor of an open one (fcntl
    /// F_DUPFD_CLOEXEC: v2.0.0's second test, where all 270 MB were copied after all). size and what lies there tell it is the one the view is of
    bool begin(const char* path, const void* data, size_t size) {
        errno = 0;
        if (fd_ >= 0 || !path || !data || !size) return false;   // (one file, for good: a place says nothing of whose it is)
        const int fd = ::open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) return false;
        uint8_t last[64];
        const size_t n = size < sizeof last ? size : sizeof last;
        struct stat st{};
        if (::fstat(fd, &st) || (uint64_t)st.st_size != size || ::pread(fd, last, n, (off_t)(size - n)) != (ssize_t)n ||
            std::memcmp(last, static_cast<const uint8_t*>(data) + size - n, n)) {
            const int why = errno;
            ::close(fd);
            errno = why ? why : ESTALE;
            return false;
        }
        fd_ = fd;
        size_ = size, first_ = (uintptr_t)data;
        return true;
    }
    /// The view is about to go
    void end() { first_ = 0; }
    /// Where these bytes of the view are in the file, plus one; 0: they are none of it
    uint64_t at(const void* data, size_t n, uint32_t* mark) {
        const uintptr_t first = first_, p = (uintptr_t)data;
        if (!first || p < first || p - first >= size_ || n > size_ - (p - first)) return 0;
        *mark = mark_of(data, n);
        left_n_.fetch_add(1, std::memory_order_relaxed), left_bytes_.fetch_add(n, std::memory_order_relaxed);
        return p - first + 1;
    }
    bool read(uint64_t at, uint32_t mark, void* data, size_t n) {
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = copy(at, data, n) && mark_of(data, n) == mark;
        const int64_t ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
        (ok ? reads_ : failed_).fetch_add(1, std::memory_order_relaxed);
        read_bytes_.fetch_add(n, std::memory_order_relaxed), read_ns_.fetch_add(ns, std::memory_order_relaxed);
        for (int64_t most = longest_ns_.load(std::memory_order_relaxed); ns > most && !longest_ns_.compare_exchange_weak(most, ns, std::memory_order_relaxed);) {}
        return ok;
    }
    /// All of them are read next, in no order (a save of the whole cache): out of one view of the file instead of a read each. Not had: a read each
    void whole(bool on) {
        std::unique_lock lk(view_mu_);
        if (on && fd_ >= 0 && !view_) {
            void* const p = ::mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, fd_, 0);
            if (p != MAP_FAILED) view_ = static_cast<const uint8_t*>(p);
        } else if (!on && view_) {
            ::munmap(const_cast<uint8_t*>(view_), size_);
            view_ = nullptr;
        }
    }
    struct Stats {
        int64_t left_n, left_bytes, reads, read_bytes, read_ns, longest_ns, failed;
    };
    /// (the longest read's time starts again with each look)
    Stats stats() { return {left_n_, left_bytes_, reads_, read_bytes_, read_ns_, longest_ns_.exchange(0), failed_}; }
    int64_t failed() const { return failed_; }

private:
    bool copy(uint64_t at, void* data, size_t n) {
        if (!at || at - 1 >= size_ || n > size_ - (at - 1)) return false;
        {
            std::shared_lock lk(view_mu_);
            if (view_) return std::memcpy(data, view_ + (at - 1), n), true;
        }
        for (size_t got = 0; got < n;) {
            const ssize_t r = ::pread(fd_, static_cast<uint8_t*>(data) + got, n - got, (off_t)(at - 1 + got));
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) return false;
            got += (size_t)r;
        }
        return true;
    }
    int fd_ = -1;
    size_t size_ = 0;
    std::atomic<uintptr_t> first_{0};
    std::shared_mutex view_mu_;
    const uint8_t* view_ = nullptr;
    std::atomic<int64_t> left_n_{0}, left_bytes_{0}, reads_{0}, read_bytes_{0}, read_ns_{0}, longest_ns_{0}, failed_{0};
};
}  // namespace pcache_entries
#endif
