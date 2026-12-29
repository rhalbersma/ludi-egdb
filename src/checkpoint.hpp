//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// Stopping and resuming a long computation.
//
//   Checkpoint c(path, tag, interval)    the one file at path, for the computation that tag names
//     c.stopping()                       true from the moment a stop is asked for (SIGINT, SIGTERM; a second one ends the
//                                        program at once): the computation comes to rest, saves and exits with
//                                        stopped_status. Cheap, from any thread
//     c.due()                            the same, and true once the interval has passed since the last save: it comes to
//                                        rest, saves and goes on
//     c.on_stop(f), c.finished()         f on a thread of its own when a stop is asked for, until finished()
//     c.save(state)                      writes the file: state(archive) names what to keep, in order. Under another name,
//                                        flushed to the disk, then renamed: a crash leaves the old file or the new one
//     c.load(state)                      reads it with the same state(archive); false: no file, another tag, or damaged
//     c.remove()                         the computation is finished
//
// The archive, the same for both directions, so that what is saved is what is loaded:
//     a(x...)                            trivially copyable values, and vectors of them (their size too)
//     a.bulk(span)                       bytes in place, of a size known beforehand
//     a.pieces(v)                        a vector of vectors of char
//     a.file(f, n)                       the first n bytes of a PositionalFile
// Everything but the small values is cut into frames of 1 MiB, each compressed (zstd, level 1) on the run's threads with
// a checksum of its content, so a file gone bad is refused, not used.

#include "durable_file.hpp"
#include "mapped_file.hpp"
#include "positional_file.hpp"

#include <zstd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <execution>
#include <filesystem>
#include <numeric>
#include <optional>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace checkpoint {

inline constexpr int stopped_status = 75;                       // sysexits.h, EX_TEMPFAIL: run it again

namespace detail {

enum Stop : int { none, asked, finished };
inline std::atomic<int> stop{ none };
static_assert(std::atomic<int>::is_always_lock_free);           // a signal handler may set it

extern "C" inline void on_stop(int signal)
{
        stop.store(asked);
        stop.notify_all();
        std::signal(signal, SIG_DFL);                           // asked twice: at once
}

inline constexpr std::size_t frame_size = std::size_t(1) << 20, buffer_size = std::size_t(64) << 20;
inline constexpr std::uint64_t magic = 0x3130'5450'4b43'4445;   // "EDCKPT01"

struct Frame { std::uint64_t offset = 0, size = 0; };
struct Trailer { Frame values{}, frames{}; std::uint64_t values_size = 0, n_frames = 0, magic = 0; };

// f(i) for i = 0 .. n - 1, side by side; true if all are
template<class F>
bool all_of_indices(std::size_t n, F const& f)
{
        std::vector<std::size_t> index(n);
        std::iota(index.begin(), index.end(), std::size_t(0));
        return std::transform_reduce(std::execution::par, index.begin(), index.end(), true, std::logical_and<>{}, f);
}

inline std::vector<char> compress(char const* data, std::size_t n)
{
        thread_local std::unique_ptr<ZSTD_CCtx, decltype([](ZSTD_CCtx* c) { ZSTD_freeCCtx(c); })> const context(ZSTD_createCCtx());
        ZSTD_CCtx_setParameter(context.get(), ZSTD_c_compressionLevel, 1);
        ZSTD_CCtx_setParameter(context.get(), ZSTD_c_checksumFlag, 1);
        std::vector<char> out(ZSTD_compressBound(n));
        std::size_t const r = ZSTD_compress2(context.get(), out.data(), out.size(), data, n);
        out.resize(ZSTD_isError(r) ? 0 : r);
        return out;
}

class Writer {
        PositionalFile& file_;
        std::uint64_t end_ = 0;
        std::vector<char> values_;
        std::vector<Frame> frames_;
        bool ok_ = true;

        Frame append(std::vector<char> const& bytes, std::atomic_ref<std::uint64_t> end, bool& ok) const
        {
                Frame const f{ end.fetch_add(bytes.size(), std::memory_order_relaxed), bytes.size() };
                ok = !bytes.empty() && file_.write_at(bytes.data(), bytes.size(), f.offset);
                return f;
        }
        void value(void const* p, std::size_t n) { values_.insert(values_.end(), static_cast<char const*>(p), static_cast<char const*>(p) + n); }

public:
        static constexpr bool loading = false;
        explicit Writer(PositionalFile& file) : file_(file) {}

        template<class... T>
        void operator()(T const&... x) { (put(x), ...); }
        template<class T>
        void put(T const& x) { static_assert(std::is_trivially_copyable_v<T>); value(&x, sizeof x); }
        template<class T>
        void put(std::vector<T> const& v)
        {
                put(std::uint64_t(v.size()));
                bulk(std::as_bytes(std::span(v)));
        }
        void bulk(std::span<std::byte const> bytes)
        {
                if (!ok_ || bytes.empty()) return;
                std::size_t const first = frames_.size(), n = (bytes.size() + frame_size - 1) / frame_size;
                frames_.resize(first + n);
                ok_ = all_of_indices(n, [&](std::size_t i) {
                        auto const part = bytes.subspan(i * frame_size, std::min(frame_size, bytes.size() - i * frame_size));
                        bool ok = false;
                        frames_[first + i] = append(compress(reinterpret_cast<char const*>(part.data()), part.size()), std::atomic_ref(end_), ok);
                        return ok;
                });
        }
        void pieces(std::vector<std::vector<char>> const& v)
        {
                std::vector<std::uint32_t> sizes(v.size());
                std::ranges::transform(v, sizes.begin(), [](auto const& p) { return std::uint32_t(p.size()); });
                put(sizes);
                std::vector<char> buffer;
                for (auto const& p : v) {
                        buffer.insert(buffer.end(), p.begin(), p.end());
                        if (buffer.size() >= buffer_size) { put(buffer); buffer.clear(); }
                }
                put(buffer);
        }
        void file(PositionalFile const& f, std::uint64_t n)
        {
                std::vector<std::byte> buffer(std::size_t(std::min<std::uint64_t>(n, buffer_size)));
                for (std::uint64_t at = 0; at < n && ok_; at += buffer.size()) {
                        auto const part = std::span(buffer).first(std::size_t(std::min<std::uint64_t>(buffer.size(), n - at)));
                        ok_ = f.read_at(part.data(), part.size(), at);
                        bulk(part);
                }
        }
        bool finish()
        {
                Trailer t{ .values_size = values_.size(), .n_frames = frames_.size(), .magic = magic };
                bool ok1 = false, ok2 = false;
                t.values = append(compress(values_.data(), values_.size()), std::atomic_ref(end_), ok1);
                t.frames = append(compress(reinterpret_cast<char const*>(frames_.data()), frames_.size() * sizeof(Frame)), std::atomic_ref(end_), ok2);
                return ok_ && ok1 && ok2 && file_.write_at(&t, sizeof t, end_);
        }
        std::uint64_t bytes() const { return end_ + sizeof(Trailer); }
};

class Reader {
        std::span<char const> file_;
        std::vector<char> values_;
        std::vector<Frame> frames_;
        std::size_t at_ = 0, frame_ = 0;
        bool ok_ = true;

        bool expand(Frame const& f, void* to, std::size_t n) const
        {
                if (f.offset > file_.size() || f.size > file_.size() - f.offset) return false;
                return ZSTD_decompress(to, n, file_.data() + f.offset, f.size) == n;
        }

public:
        static constexpr bool loading = true;
        explicit Reader(std::span<char const> file) : file_(file)
        {
                Trailer t;
                ok_ = file.size() >= sizeof t;
                if (!ok_) return;
                std::memcpy(&t, file.data() + file.size() - sizeof t, sizeof t);
                ok_ = t.magic == magic && t.values_size <= buffer_size && t.n_frames <= file.size();
                if (!ok_) return;
                values_.resize(t.values_size);
                frames_.resize(t.n_frames);
                ok_ = expand(t.values, values_.data(), values_.size()) && expand(t.frames, frames_.data(), frames_.size() * sizeof(Frame));
        }
        bool ok() const { return ok_; }
        void refuse() { ok_ = false; }

        template<class... T>
        void operator()(T&... x) { (get(x), ...); }
        template<class T>
        void get(T& x)
        {
                static_assert(std::is_trivially_copyable_v<T>);
                ok_ = ok_ && sizeof x <= values_.size() - at_;
                if (!ok_) return;
                std::memcpy(&x, values_.data() + at_, sizeof x);
                at_ += sizeof x;
        }
        template<class T>
        void get(std::vector<T>& v)
        {
                std::uint64_t n = 0;
                get(n);
                ok_ = ok_ && n * sizeof(T) <= (frames_.size() - frame_) * frame_size;
                if (!ok_) return;
                v.resize(n);
                bulk(std::as_writable_bytes(std::span(v)));
        }
        void bulk(std::span<std::byte> bytes)
        {
                std::size_t const first = frame_, n = (bytes.size() + frame_size - 1) / frame_size;
                ok_ = ok_ && n <= frames_.size() - frame_;
                if (!ok_) return;
                frame_ += n;
                ok_ = all_of_indices(n, [&](std::size_t i) {
                        auto const part = bytes.subspan(i * frame_size, std::min(frame_size, bytes.size() - i * frame_size));
                        return expand(frames_[first + i], part.data(), part.size());
                });
        }
        void pieces(std::vector<std::vector<char>>& v)
        {
                std::vector<std::uint32_t> sizes;
                get(sizes);
                if (!ok_) return;
                v.assign(sizes.size(), {});
                std::vector<char> buffer;
                std::size_t at = 0;
                get(buffer);
                for (std::size_t i = 0; i < v.size() && ok_; ++i) {
                        if (at == buffer.size() && sizes[i] != 0) { get(buffer); at = 0; }
                        ok_ = ok_ && sizes[i] <= buffer.size() - at;
                        if (!ok_) return;
                        v[i].assign(buffer.begin() + std::ptrdiff_t(at), buffer.begin() + std::ptrdiff_t(at + sizes[i]));
                        at += sizes[i];
                }
        }
        void file(PositionalFile const& f, std::uint64_t n)
        {
                std::vector<std::byte> buffer(std::size_t(std::min<std::uint64_t>(n, buffer_size)));
                for (std::uint64_t at = 0; at < n && ok_; at += buffer.size()) {
                        auto const part = std::span(buffer).first(std::size_t(std::min<std::uint64_t>(buffer.size(), n - at)));
                        bulk(part);
                        ok_ = ok_ && f.write_at(part.data(), part.size(), at);
                }
        }
};

} // namespace detail

class Checkpoint {
        using Clock = std::chrono::steady_clock;
        std::string path_, tag_;
        Clock::duration interval_;
        std::atomic<Clock::rep> next_;
        std::atomic<std::int64_t> polls_;                       // tests: a stop at the n-th question (0: none)
        std::jthread keeper_;

        void restart() { next_ = (Clock::now() + interval_).time_since_epoch().count(); }

public:
        // interval zero: saved on a stop only
        Checkpoint(std::string path, std::string tag, Clock::duration interval, std::int64_t polls = 0)
                : path_(std::move(path)), tag_(std::move(tag)), interval_(interval), polls_(polls)
        {
                if (interval_ == Clock::duration::zero()) next_ = Clock::time_point::max().time_since_epoch().count(); else restart();
                std::signal(SIGINT, detail::on_stop);
                std::signal(SIGTERM, detail::on_stop);
        }
        ~Checkpoint() { finished(); }
        bool stopping()
        {
                if (polls_.load(std::memory_order_relaxed) > 0 && polls_.fetch_sub(1, std::memory_order_relaxed) == 1) detail::stop = detail::asked;
                return stop_asked();
        }
        static bool stop_asked() { return detail::stop.load(std::memory_order_relaxed) == detail::asked; }
        bool due() { return stopping() || Clock::now().time_since_epoch().count() >= next_.load(std::memory_order_relaxed); }
        template<class F>
        void on_stop(F f)
        {
                keeper_ = std::jthread([f] {
                        detail::stop.wait(detail::none);
                        if (stop_asked()) f();
                });
        }
        void finished()
        {
                if (!keeper_.joinable()) return;
                int none = detail::none;
                if (detail::stop.compare_exchange_strong(none, detail::finished)) detail::stop.notify_all();
                keeper_.join();
        }
        bool exists() const { return std::filesystem::exists(path_); }
        std::string const& path() const { return path_; }

        // the bytes written; none: it failed, and an older file is still there
        template<class State>
        std::optional<std::uint64_t> save(State&& state)
        {
                std::filesystem::create_directories(std::filesystem::path(path_).parent_path());
                std::string const part = path_ + ".part";
                std::uint64_t bytes = 0;
                {
                        auto file = PositionalFile::create(part);
                        if (!file) return {};
                        detail::Writer w(*file);
                        w(std::vector<char>(tag_.begin(), tag_.end()));
                        state(w);
                        if (!w.finish()) return {};
                        bytes = w.bytes();
                }
                if (interval_ != Clock::duration::zero()) restart();
                return publish(part, path_) ? std::optional(bytes) : std::nullopt;
        }
        template<class State>
        bool load(State&& state) const
        {
                auto const file = MappedFile::open(path_);
                if (!file) return false;
                detail::Reader r(std::span(reinterpret_cast<char const*>(file->data()), file->size()));
                std::vector<char> tag;
                r(tag);
                if (!std::ranges::equal(tag, tag_)) return false;
                state(r);
                return r.ok();
        }
        void remove() const { std::error_code ec; std::filesystem::remove(path_, ec); }

        // a file written under the name part, on the disk under the name path
        static bool publish(std::string const& part, std::string const& path)
        {
                std::FILE* const f = std::fopen(part.c_str(), "r+b");
                if (f == nullptr) return false;
                bool const synced = sync_file(f);
                return std::fclose(f) == 0 && synced && durable_rename(part, path);
        }
};

} // namespace checkpoint
