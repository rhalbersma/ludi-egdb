#ifndef EGDB_HUGE_PAGES_HPP
#define EGDB_HUGE_PAGES_HPP

// An allocator for the tables that a pass touches at random: from one huge page (2 MiB) on, whole huge pages where the
// kernel allows them, so that a lookup does not cost a TLB miss as well; smaller arrays as std::allocator has them.
//
//   std::vector<std::uint8_t, HugePages<std::uint8_t>> cells(n);
#include <cstddef>
#include <limits>
#include <new>
#ifdef __linux__
#include <sys/mman.h>
#endif

template<class T>
struct HugePages {
        using value_type = T;
        static constexpr std::size_t page = std::size_t(1) << 21;

        HugePages() = default;
        template<class U> constexpr HugePages(HugePages<U> const&) noexcept {}

        [[nodiscard]] T* allocate(std::size_t n)
        {
                if (n > (std::numeric_limits<std::size_t>::max() - page) / sizeof(T)) throw std::bad_array_new_length();
                std::size_t const bytes = n * sizeof(T);
                if (bytes < page) return static_cast<T*>(::operator new(bytes, std::align_val_t(alignof(T))));
                std::size_t const span = whole(bytes);
                void* const p = ::operator new(span, std::align_val_t(page));
#ifdef MADV_HUGEPAGE
                ::madvise(p, span, MADV_HUGEPAGE);              // a hint: base pages if it fails
#endif
                return static_cast<T*>(p);
        }

        void deallocate(T* p, std::size_t n) noexcept
        {
                ::operator delete(p, std::align_val_t(n * sizeof(T) < page ? alignof(T) : page));
        }

        friend constexpr bool operator==(HugePages const&, HugePages const&) noexcept { return true; }

private:
        static constexpr std::size_t whole(std::size_t bytes) { return (bytes + page - 1) / page * page; }
};

#endif
