//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

#pragma once

// One file per material, as the Syzygy tables have it: every sub-table of the material (wdl with white to move, wdl
// with black to move, the depth of one side) in one file, the sections grouped by kind:
//
//   header        64 bytes: magic, the number of sub-tables, the size of the front part and its CRC32C, the file size
//   directory     one entry per sub-table: what it is, how it is coded, where its sections are
//   grammars      per sub-table: the symbols (and the Huffman code table)
//   page indexes  per sub-table: top, then pri (tables.hpp)
//   small data    the page of every sub-table of at most one page
//   (every pri and every data section starts on a 4 KiB boundary of the file; top on a cache line)
//   -- the front part ends here: it is small and is read once when the file is opened --
//   data          the pages of every larger sub-table, each sub-table starting on a 4 KiB boundary of the file
//   64 zero bytes (a lookup reads a few bytes past the line it decodes)
//
// A file too large to be held until it is written has the front part last (PACK_MAGIC_LAST): the header, padded to a page; the data
// of the larger sub-tables as they are finished; then, from a page boundary on, the front part without the header, 64 zero
// bytes or more to the end of a page, and the 8 bytes of a checksum. Its offsets are from the start of the file as well.
//
// A sub-table's last page stops after its last line, so a small sub-table takes its header and lines and no more.
// A sub-table that is a single value has a directory entry and nothing else. The file is written once, front to back.

#include "tables.hpp"
#include <xstd/ints/memory.hpp>      // align_up, align_down, is_aligned
#include <string>
#include <vector>

namespace sl {

constexpr char PACK_MAGIC[8] = { 'E', 'G', 'D', 'B', 'P', 'K', '2', 0 };
constexpr char PACK_MAGIC_LAST[8] = { 'E', 'G', 'D', 'B', 'P', 'K', '3', 0 };      // the front part after the data

struct PackHeader {
        char magic[8];
        std::uint32_t subtables, front_crc;                     // CRC32C of the front part after this header
        std::uint64_t front_bytes, file_bytes;
        std::uint8_t unused[32];
};
static_assert(sizeof(PackHeader) == 64);

constexpr std::size_t LAST_TRAILER = 8;                         // the checksum after the last page
inline std::uint64_t last_part_bytes(std::uint64_t front_bytes) { return xstd::align_up(front_bytes + 64, std::uint64_t(4096)); }

enum : std::uint32_t { SEC_GRA, SEC_HUF, SEC_TOP, SEC_PRI, SEC_DAT, SECTIONS };

struct PackEntry {
        std::uint32_t kind, side;                               // the caller's: e.g. 0 wdl, 1 depth; the side to move
        std::uint32_t is_const, const_value;
        std::uint32_t line_bytes, code_bits, header, pages;
        std::uint64_t positions;
        std::uint64_t off[SECTIONS], len[SECTIONS];             // from the start of the file, in bytes
};
static_assert(sizeof(PackEntry) == 40 + 16 * SECTIONS);

struct PackItem { std::uint32_t kind, side; Packed const* p; };

struct PackSizes { std::uint64_t file = 0, front = 0, directory = 0, grammar = 0, index = 0, small_data = 0, data = 0, alignment = 0; };

inline std::uint64_t dat_bytes(Packed const& p) { return p.dat.size() - 4096 + p.last_page_bytes; }

inline PackEntry entry_of(PackItem const& item)
{
        Packed const& p = *item.p;
        PackEntry e{};
        e.kind = item.kind; e.side = item.side;
        e.is_const = p.is_const; e.const_value = std::uint32_t(p.const_value);
        e.line_bytes = p.C; e.code_bits = p.W; e.header = std::uint32_t(p.H); e.pages = std::uint32_t(p.pri.size()); e.positions = p.positions;
        return e;
}

// The sections of the front part after the directory, appended to out: grammars, page indexes, small data. out's first byte
// is byte `base` of the file (a page boundary), which the offsets in dir count from
inline void append_sections(std::vector<std::uint8_t>& out, std::uint64_t base, std::vector<PackItem> const& items, std::vector<PackEntry>& dir, PackSizes& z)
{
        auto const put = [&](PackEntry& e, std::uint32_t sec, void const* p, std::size_t n, std::size_t a) {
                std::size_t const at = xstd::align_up(out.size(), a);
                z.alignment += at - out.size();
                out.resize(at, 0);
                e.off[sec] = base + at; e.len[sec] = n;
                out.insert(out.end(), static_cast<std::uint8_t const*>(p), static_cast<std::uint8_t const*>(p) + n);
        };
        std::size_t mark = out.size();
        for (std::size_t i = 0; i < items.size(); ++i) {
                Packed const& p = *items[i].p;
                if (p.is_const) continue;
                put(dir[i], SEC_GRA, p.gra.data(), p.gra.size(), 8);
                if (p.W == 0) put(dir[i], SEC_HUF, p.huf.data(), p.huf.size(), 8);
        }
        z.grammar = out.size() - mark; mark = out.size();
        for (std::size_t i = 0; i < items.size(); ++i) {
                Packed const& p = *items[i].p;
                if (p.is_const) continue;
                put(dir[i], SEC_TOP, p.top.data(), 8 * p.top.size(), 64);
        }
        // an entry of top names 512 entries of pri: exactly one 4 KiB page of the file
        for (std::size_t i = 0; i < items.size(); ++i) {
                Packed const& p = *items[i].p;
                if (!p.is_const) put(dir[i], SEC_PRI, p.pri.data(), 8 * p.pri.size(), 4096);
        }
        z.index = out.size() - mark; mark = out.size();
        for (std::size_t i = 0; i < items.size(); ++i) {
                Packed const& p = *items[i].p;
                if (!p.is_const && p.pri.size() == 1) put(dir[i], SEC_DAT, p.dat.data(), dat_bytes(p), 4096);
        }
        z.small_data = out.size() - mark;
}

// the file's bytes
inline std::vector<std::uint8_t> pack(std::vector<PackItem> const& items, PackSizes* sizes = nullptr)
{
        std::vector<std::uint8_t> out(sizeof(PackHeader) + items.size() * sizeof(PackEntry), 0);
        std::vector<PackEntry> dir;
        for (PackItem const& item : items) dir.push_back(entry_of(item));
        PackSizes z;
        z.directory = out.size();
        append_sections(out, 0, items, dir, z);
        z.front = out.size();
        std::size_t const mark = out.size();
        for (std::size_t i = 0; i < items.size(); ++i) {
                Packed const& p = *items[i].p;
                if (p.is_const || p.pri.size() <= 1) continue;
                std::size_t const at = xstd::align_up(out.size(), std::size_t(4096));
                z.alignment += at - out.size();
                out.resize(at, 0);
                dir[i].off[SEC_DAT] = at; dir[i].len[SEC_DAT] = dat_bytes(p);
                out.insert(out.end(), p.dat.begin(), p.dat.begin() + std::ptrdiff_t(dat_bytes(p)));
        }
        z.data = out.size() - mark;
        out.resize(out.size() + 64, 0);
        z.file = out.size();
        std::memcpy(out.data() + sizeof(PackHeader), dir.data(), dir.size() * sizeof(PackEntry));
        PackHeader h{};
        std::memcpy(h.magic, PACK_MAGIC, 8);
        h.subtables = std::uint32_t(items.size());
        h.front_bytes = z.front; h.file_bytes = z.file;
        h.front_crc = crc32c(out.data() + sizeof(PackHeader), z.front - sizeof(PackHeader));
        std::memcpy(out.data(), &h, sizeof h);
        if (sizes) *sizes = z;
        return out;
}

// The front part of a file with its data first (PACK_MAGIC_LAST), at byte `base` of it: whole pages. dir: the entries, with the place
// of the data already written of every sub-table of more than one page. h: the header's counts, sizes and CRC, all but the file's size
inline std::vector<std::uint8_t> last_part(std::uint64_t base, std::vector<PackItem> const& items, std::vector<PackEntry> dir, PackHeader& h)
{
        std::vector<std::uint8_t> out(items.size() * sizeof(PackEntry), 0);
        PackSizes z;
        append_sections(out, base, items, dir, z);
        std::memcpy(out.data(), dir.data(), dir.size() * sizeof(PackEntry));
        std::memcpy(h.magic, PACK_MAGIC_LAST, 8);
        h.subtables = std::uint32_t(items.size());
        h.front_bytes = out.size();
        h.front_crc = crc32c(out.data(), out.size());
        out.resize(last_part_bytes(h.front_bytes), 0);
        return out;
}

struct Package {
        std::uint8_t const* base = nullptr;
        std::size_t size = 0;
        std::vector<MappedFile> files;                          // the file that base points into (empty in an arena)
        std::vector<PackEntry> dir;
        std::vector<Table> tables;                              // one per directory entry
};

// a mapped package: the header, the front part's CRC and every section's bounds are checked, then each sub-table as
// tables.hpp checks it
inline bool open_package(std::uint8_t const* base, std::size_t size, Package& K, std::string const& name, std::string* why = nullptr, bool validate = true)
{
        auto const fail = [&](char const* m) { if (why) *why = name + ": " + m; return false; };
        PackHeader h;
        if (size < sizeof h) return fail("too short");
        std::memcpy(&h, base, sizeof h);
        bool const last = std::memcmp(h.magic, PACK_MAGIC_LAST, 8) == 0;
        if (!last && std::memcmp(h.magic, PACK_MAGIC, 8) != 0) return fail("not a package");
        std::size_t const directory = h.subtables * sizeof(PackEntry), before = last ? 0 : sizeof h;    // the header is in the front part, or not
        if (h.file_bytes != size || h.front_bytes > size || h.front_bytes < before + directory) return fail("sizes in the header");
        if (last && last_part_bytes(h.front_bytes) + LAST_TRAILER + 4096 > size) return fail("sizes in the header");
        std::uint8_t const* const front = last ? base + (size - LAST_TRAILER - last_part_bytes(h.front_bytes)) : base + sizeof h;
        if (crc32c(front, h.front_bytes - before) != h.front_crc) return fail("CRC of the front part");
        K.base = base; K.size = size;
        K.dir.resize(h.subtables);
        std::memcpy(K.dir.data(), front, directory);
        K.tables.resize(h.subtables);
        for (std::size_t i = 0; i < K.dir.size(); ++i) {
                PackEntry const& e = K.dir[i];
                Parts P;
                P.is_const = e.is_const; P.const_value = int(e.const_value);
                if (!P.is_const) {
                        for (std::uint32_t s = 0; s < SECTIONS; ++s) if (e.off[s] > size || e.len[s] > size - e.off[s]) return fail("a section lies outside the file");
                                        // alignment: the mapping starts on a page, so offsets in the file are offsets in memory. A line of the
                        // data and a line of pri start on a cache line; pri and the data start on a page
                        if (!xstd::is_aligned(base, 4096)) return fail("the file is not mapped on a page boundary");
                        for (std::uint32_t sec : { SEC_TOP, SEC_PRI, SEC_DAT }) if (!xstd::is_aligned(e.off[sec], 64)) return fail("a section does not start on a cache line");
                        if (e.line_bytes != 64) return fail("lines are not cache lines");
                        for (std::uint32_t sec : { SEC_PRI, SEC_DAT }) if (!xstd::is_aligned(e.off[sec], 4096)) return fail("pri or data does not start on a page of the file");
                        P.C = e.line_bytes; P.W = e.code_bits; P.H = Header(e.header); P.positions = e.positions;
                        P.dat = base + e.off[SEC_DAT]; P.n_dat = e.len[SEC_DAT];
                        P.pri = reinterpret_cast<std::uint64_t const*>(base + e.off[SEC_PRI]); P.n_pri = e.len[SEC_PRI];
                        P.top = reinterpret_cast<std::uint64_t const*>(base + e.off[SEC_TOP]); P.n_top = e.len[SEC_TOP];
                        P.gra = base + e.off[SEC_GRA]; P.n_gra = e.len[SEC_GRA];
                        P.huf = base + e.off[SEC_HUF];
                        if (P.W == 0 && e.len[SEC_HUF] < 2) return fail("no code table");
                }
                if (!open_parts(P, K.tables[i], name + " sub-table " + std::to_string(i), why, validate)) return false;
        }
        return true;
}

// a package of sub-table i alone, its sections as they are
inline std::vector<std::uint8_t> pack_one(Package const& K, std::size_t i)
{
        PackEntry const& e = K.dir[i];
        Packed p;
        p.is_const = e.is_const; p.const_value = int(e.const_value);
        p.C = e.line_bytes; p.W = e.code_bits; p.H = Header(e.header); p.positions = e.positions;
        auto const copy = [&](std::uint32_t sec, auto& to) {
                to.resize(e.len[sec] / sizeof to[0]);
                if (!to.empty()) std::memcpy(to.data(), K.base + e.off[sec], e.len[sec]);
        };
        if (!p.is_const) {                                      // last_page_bytes 4096: the data as long as its section
                copy(SEC_GRA, p.gra); copy(SEC_HUF, p.huf); copy(SEC_TOP, p.top); copy(SEC_PRI, p.pri); copy(SEC_DAT, p.dat);
        }
        return pack({ { e.kind, e.side, &p } });
}

// a package file, mapped: the data after the front part without read-ahead
inline bool open_package(std::string const& path, Package& K, std::string* why = nullptr, bool validate = true)
{
        std::size_t size;
        std::uint8_t const* const base = map_file(path, size, K.files);
        if (!open_package(base, size, K, path, why, validate)) return false;
        PackHeader h;
        std::memcpy(&h, base, sizeof h);
        // from the page after the front part; a front part at the end has been read by now
        if (!K.files.empty()) K.files.back().advise_random(std::memcmp(h.magic, PACK_MAGIC_LAST, 8) == 0 ? 0 : h.front_bytes);
        return true;
}

}       // namespace sl
