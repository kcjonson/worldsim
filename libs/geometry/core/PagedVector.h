#pragma once

#include "Shared.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <type_traits>
#include <utility>
#include <vector>

namespace geometry {

	// A growable array in small pages that its copies share. A copy costs the list of its pages, and whoever changes an
	// element copies the page it is on, if anyone else holds that. So either side of a copy can be changed and neither sees
	// it in the other, and a copy can be read on one thread while the other side is changed on another.
	//
	// Changing goes through write(), so that the compiler finds a change that would have reached a copy. What write() gives is
	// good until the next copy is taken. What operator[] gives is good until the next write() to the same page: that may leave
	// it on a page that is someone else's.
	//
	// Growing never moves an element. Pages nothing was written to are all one page, so growing by any size is cheap.
	template <typename T>
	class PagedVector {
		// A patch changes a few elements here and there, so a page is about as much as is copied for each. What has memory
		// of its own costs an allocation or a count for each element, and not its bytes.
		static constexpr std::size_t kPageBytes = 2048;
		static constexpr std::size_t kPageOfOwners = 16;

	  public:
		static constexpr std::size_t kPageSize =
			std::is_trivially_copyable_v<T> ? std::bit_floor(std::max<std::size_t>(kPageBytes / sizeof(T), 1)) : kPageOfOwners;
		static constexpr int		 kPageShift = std::countr_zero(kPageSize);
		static constexpr std::size_t kPageMask = kPageSize - 1;

		std::size_t size() const { return count; }
		bool		empty() const { return count == 0; }

		const T& operator[](std::size_t i) const { return table[i >> kPageShift][i & kPageMask]; }
		const T& back() const { return (*this)[count - 1]; }

		// The pages in order, for a reader that indexes them itself. A write shows in it, and it is valid until the next
		// growth adds a page.
		const T* const* pageTable() const { return table.data(); }

		T& write(std::size_t i) {
			assert(i < count);
			const std::size_t at = i >> kPageShift;
			Page&			  page = groups[at / kPagesInGroup].write()[at % kPagesInGroup].write();
			table[at] = page.data();
			return page[i & kPageMask];
		}

		void push_back(const T& value) {
			if (count == table.size() * kPageSize) {
				addPage(Shared<Page>::of(pageOf(value)));
				++count;
				return;
			}
			++count;
			write(count - 1) = value;
		}
		void pop_back() { --count; }

		// New elements are T{}.
		void growTo(std::size_t size) {
			while (count < std::min(size, table.size() * kPageSize)) { // may hold what was popped
				push_back(T{});
			}
			while (table.size() * kPageSize < size) {
				if (table.size() % kPagesInGroup == 0) {
					groups.push_back(blankGroup());
					table.insert(table.end(), kPagesInGroup, blankGroup()->front()->data());
				} else {
					addPage(blankGroup()->front());
				}
			}
			count = std::max(count, size);
		}

		class ConstIterator {
		  public:
			using value_type = T;
			using difference_type = std::ptrdiff_t;

			ConstIterator() = default;
			ConstIterator(const PagedVector* owner, std::size_t at)
				: owner(owner),
				  at(at) {}
			const T&	   operator*() const { return (*owner)[at]; }
			ConstIterator& operator++() {
				++at;
				return *this;
			}
			ConstIterator operator++(int) {
				const ConstIterator before = *this;
				++at;
				return before;
			}
			bool operator==(const ConstIterator& other) const { return at == other.at; }

		  private:
			const PagedVector* owner = nullptr;
			std::size_t		   at = 0;
		};
		ConstIterator begin() const { return {this, 0}; }
		ConstIterator end() const { return {this, count}; }

		// All of it, element by element, for who wants it apart from any pages.
		operator std::vector<T>() const { return std::vector<T>(begin(), end()); }

	  private:
		// A copy counts itself in once for each group, and not for each page.
		static constexpr std::size_t kPagesInGroup = 64;

		using Page = std::array<T, kPageSize>;
		using Group = std::array<Shared<Page>, kPagesInGroup>;

		// What has no default takes its first element in every slot.
		static Page pageOf(const T& value) {
			if constexpr (std::is_default_constructible_v<T>) {
				Page page{};
				page.front() = value;
				return page;
			} else {
				return [&value]<std::size_t... kSlot>(std::index_sequence<kSlot...>) {
					return Page{((void)kSlot, value)...};
				}(std::make_index_sequence<kPageSize>{});
			}
		}

		static const Shared<Group>& blankGroup() {
			static const Shared<Group> blank = [] {
				Group group;
				group.fill(Shared<Page>::of());
				return Shared<Group>::of(group);
			}();
			return blank;
		}

		void addPage(Shared<Page> page) {
			const std::size_t slot = table.size() % kPagesInGroup;
			if (slot == 0) {
				groups.push_back(Shared<Group>::of());
			}
			table.push_back(page->data());
			groups.back().write()[slot] = std::move(page);
		}

		std::vector<Shared<Group>> groups;
		std::vector<const T*>	   table; // where each page is, so that reading takes one step to it
		std::size_t				   count = 0;
	};

} // namespace geometry
