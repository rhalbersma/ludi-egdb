//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// The values of a finished material on disk between two builds: every slot of every stored side to move, a byte each (two
// where a value does not fit), in blocks of 65,536 slots, each a zstd frame of level 1 with its checksum. Written and read
// a block at a time, side by side: these files are read whole by every material that leads into this one, and removed
// after the last, so what counts is the time to write them once and to read them often, not their last bytes.
//
//   header             the tag, the slots, the sides to move, the bytes per slot, the blocks
//   offsets            64 bits per block, and the end: side by side, block by block; then the XXH64 of all before it
//   blocks

#include "mapped_file.hpp"
#include <zstd.h>
#include <boost/hash2/xxhash.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <numeric>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class ValueFile
{
        static_assert(std::endian::native == std::endian::little);
        struct Header {
                std::array<char, 8> magic{ 'L', 'U', 'D', 'I', 'V', 'A', 'L', '1' };
                std::array<char, 96> tag{};
                std::uint64_t slots = 0, blocks = 0;            // blocks: of all sides
                std::uint32_t sides = 0, width = 0;             // width: bytes per slot
        };

        MappedFile file_;
        Header header_;
        std::vector<std::uint64_t> offsets_;

        static std::uint64_t hash(std::uint8_t const* p, std::size_t n)
        {
                boost::hash2::xxhash_64 h;
                h.update(p, n);
                return h.result();
        }

public:
        static constexpr std::uint64_t BLOCK = std::uint64_t(1) << 16;  // slots
        static constexpr std::uint64_t blocks(std::uint64_t slots) { return (slots + BLOCK - 1) / BLOCK; }

        std::uint64_t slots() const { return header_.slots; }
        bool wide() const { return header_.width == 2; }
        std::uint64_t bytes() const { return file_.size(); }

        // The values(side, lo, out) of the slots lo, lo + 1, ... to path, by way of path.part; the bytes written, 0: failed
        template<class ExecutionPolicy, class Values>
        static std::uint64_t write(std::string const& path, std::string_view tag, std::uint64_t slots, int sides, bool wide, Values const& values, ExecutionPolicy const& policy)
        {
                Header h;
                if (tag.size() >= h.tag.size()) return 0;
                std::ranges::copy(tag, h.tag.begin());
                std::uint64_t const per_side = blocks(slots);
                h.slots = slots; h.blocks = per_side * std::uint64_t(sides); h.sides = std::uint32_t(sides); h.width = wide ? 2 : 1;
                std::vector<std::vector<char>> packed(h.blocks);
                std::for_each(policy, packed.begin(), packed.end(), [&](std::vector<char>& z) {
                        thread_local std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> const cx(ZSTD_createCCtx(), &ZSTD_freeCCtx);
                        thread_local std::vector<std::uint16_t> v(BLOCK);
                        thread_local std::vector<std::uint8_t> narrow(BLOCK);
                        thread_local std::vector<char> buffer(ZSTD_compressBound(2 * BLOCK));
                        std::uint64_t const k = std::uint64_t(&z - packed.data()), lo = k % per_side * BLOCK;
                        std::span const out = std::span(v).first(std::min(BLOCK, slots - lo));
                        values(int(k / per_side), lo, out);
                        if (!wide) std::ranges::transform(out, narrow.begin(), [](std::uint16_t x) { return std::uint8_t(x); });
                        ZSTD_CCtx_setParameter(cx.get(), ZSTD_c_compressionLevel, 1);
                        ZSTD_CCtx_setParameter(cx.get(), ZSTD_c_checksumFlag, 1);
                        std::size_t const n = wide ? ZSTD_compress2(cx.get(), buffer.data(), buffer.size(), out.data(), 2 * out.size())
                                                   : ZSTD_compress2(cx.get(), buffer.data(), buffer.size(), narrow.data(), out.size());
                        if (!ZSTD_isError(n)) z.assign(buffer.data(), buffer.data() + n);
                });
                if (std::ranges::any_of(packed, &std::vector<char>::empty)) return 0;
                std::vector<std::uint8_t> front(sizeof h + 8 * (h.blocks + 1));
                std::vector<std::uint64_t> at(h.blocks + 1, front.size() + 8);
                std::transform_inclusive_scan(packed.begin(), packed.end(), at.begin() + 1, std::plus(), [](auto const& z) { return std::uint64_t(z.size()); }, at.front());
                std::memcpy(front.data(), &h, sizeof h);
                std::memcpy(front.data() + sizeof h, at.data(), 8 * at.size());
                std::uint64_t const x = hash(front.data(), front.size());
                std::filesystem::create_directories(std::filesystem::path(path).parent_path());
                std::string const part = path + ".part";
                {
                        std::ofstream f(part, std::ios::binary | std::ios::trunc);
                        f.write(reinterpret_cast<char const*>(front.data()), std::streamsize(front.size()));
                        f.write(reinterpret_cast<char const*>(&x), sizeof x);
                        for (auto const& z : packed) f.write(z.data(), std::streamsize(z.size()));
                        if (!f.flush()) return 0;
                }
                std::filesystem::rename(part, path);
                return at.back();
        }

        bool open(std::string const& path, std::string_view tag, std::uint64_t slots, int sides, std::string* why)
        {
                auto const fail = [&](std::string const& w) { *why = path + ": " + w; return false; };
                if (!std::filesystem::exists(path)) { *why = "missing " + path; return false; }
                auto f = MappedFile::open(path);
                if (!f) return fail(f.error());
                file_ = std::move(*f);
                if (file_.size() < sizeof header_) return fail("too short");
                std::memcpy(&header_, file_.data(), sizeof header_);
                if (header_.magic != Header().magic) return fail("not a file of values (written by an older tbgen?)");
                if (std::string_view(header_.tag.data()) != tag) return fail("a file for \"" + std::string(header_.tag.data()) + "\", not \"" + std::string(tag) + "\"");
                if (header_.slots != slots || header_.sides != std::uint32_t(sides) || header_.blocks != blocks(slots) * std::uint64_t(sides) || (header_.width != 1 && header_.width != 2))
                        return fail("of another material");
                std::size_t const front = sizeof header_ + 8 * (header_.blocks + 1);
                std::uint64_t x = 0;
                if (file_.size() < front + 8) return fail("too short");
                std::memcpy(&x, file_.data() + front, 8);
                offsets_.resize(header_.blocks + 1);
                std::memcpy(offsets_.data(), file_.data() + sizeof header_, 8 * offsets_.size());
                if (x != hash(file_.data(), front)) return fail("a damaged header");
                if (offsets_.back() != file_.size()) return fail("not whole");
                return true;
        }

        // the values of block b of a side to move, to the start of out: T as wide as the file's slots
        template<class T>
        bool read(int side, std::uint64_t b, std::span<T> out) const
        {
                thread_local std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> const dx(ZSTD_createDCtx(), &ZSTD_freeDCtx);
                std::uint64_t const k = std::uint64_t(side) * blocks(header_.slots) + b;
                std::size_t const want = std::size_t(std::min(BLOCK, header_.slots - b * BLOCK)) * sizeof(T);
                return sizeof(T) == header_.width && out.size_bytes() >= want
                    && ZSTD_decompressDCtx(dx.get(), out.data(), want, file_.data() + offsets_[k], offsets_[k + 1] - offsets_[k]) == want;
        }
};
