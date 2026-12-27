#pragma once

#include "Clock.h"
#include "Memory.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

// Storage that versions of a mesh share. A version that was handed on is never written again: whoever makes the next one
// copies a page before it first changes something on it.
//
// Whether to copy goes by who made the page, never by who still reads it, so a play copies the same on every run.

namespace geometry::globe {

	// What all versions of one mesh hold together, each page once.
	struct ShareLedger {
		std::atomic<std::int64_t> bytes = 0;
	};

	// Whoever makes one version. Its pages carry its stamp, and once sealed it can't change any.
	class ShareWriter {
	  public:
		static constexpr std::uint64_t kBlankStamp = 0;

		explicit ShareWriter(std::shared_ptr<ShareLedger> ledger, std::int64_t held = 0)
			: ledger(std::move(ledger)),
			  own(nextStamp()),
			  held(held) {}
		~ShareWriter() = default;
		ShareWriter(const ShareWriter&) = delete;
		ShareWriter& operator=(const ShareWriter&) = delete;

		std::uint64_t stamp() const { return own; }
		void		  seal() { own = kSealed; }
		bool		  isSealed() const { return own == kSealed; }

		const std::shared_ptr<ShareLedger>& sharedLedger() const { return ledger; }

		// The bytes of this version's pages, those it shares too.
		std::int64_t heldBytes() const { return held; }
		std::int64_t copiedBytes() const { return copied; }
		double		 copySeconds() const { return seconds; }

		void noteHeld(std::int64_t more) { held += more; }
		// A page of `bytes` in the place of one of `instead`, which is 0 for one that had nothing on it.
		void noteMade(std::int64_t bytes, std::int64_t instead, prototype::Clock::time_point begun) {
			held += bytes - instead;
			if (instead > 0) {
				copied += bytes;
				seconds += prototype::secondsSince(begun);
			}
		}

	  private:
		static constexpr std::uint64_t kSealed = std::numeric_limits<std::uint64_t>::max();

		static std::uint64_t nextStamp() {
			static std::atomic<std::uint64_t> next = kBlankStamp + 1;
			return next.fetch_add(1, std::memory_order_relaxed);
		}

		std::shared_ptr<ShareLedger> ledger;
		std::uint64_t				 own;
		std::int64_t				 held;
		std::int64_t				 copied = 0;
		double						 seconds = 0.0;
	};

	// How a copy is made: with pages of its own at once, or with the other's until it changes them.
	struct Carry {
		ShareWriter& writer;
		bool		 isDeep = false;
	};

	// The pages of one array that a version copied, for the bench to tell what copying goes into. Counted afterwards by comparing
	// two versions, so that making one costs nothing more.
	struct CopiedPages {
		std::int64_t leaves = 0;
		std::int64_t leafBytes = 0;
		std::int64_t branches = 0;
		std::int64_t branchBytes = 0;

		std::int64_t bytes() const { return leafBytes + branchBytes; }
	};

	template <typename Held>
	class SharedPage {
	  public:
		SharedPage() = default;
		SharedPage(const SharedPage& other)
			: page(other.page) {
			if (page != nullptr) {
				page->readers.fetch_add(1, std::memory_order_relaxed);
			}
		}
		SharedPage(SharedPage&& other) noexcept
			: page(std::exchange(other.page, nullptr)) {}
		SharedPage& operator=(SharedPage other) noexcept {
			std::swap(page, other.page);
			return *this;
		}
		~SharedPage() { letGo(); }

		// One that stands for nothing, whoever reads it.
		static SharedPage blank(const Held& held) { return SharedPage(new Page(held)); }

		explicit	operator bool() const { return page != nullptr; }
		const Held& operator*() const { return page->held; }
		const Held* operator->() const { return &page->held; }
		bool		operator==(const SharedPage& other) const { return page == other.page; }

		std::int64_t bytes() const { return page == nullptr ? 0 : page->bytes; }

		// To change it, after a copy if another made it.
		Held& write(ShareWriter& writer) {
			if (page->stamp != writer.stamp()) {
				const Held& from = page->held;
				replace(writer, [&from] { return new Page(from); });
			}
			return page->held;
		}

		// Copies it, so that what it holds is counted.
		void make(const Held& held, ShareWriter& writer) {
			replace(writer, [&held] { return new Page(held); });
		}

		// Counts it again, by what its maker has put into it since: `heapBytes` says how much of its own something holds beside
		// its size. For a page of this writer's; any other is left as it is.
		template <typename HeapBytes>
		void recount(ShareWriter& writer, const HeapBytes& heapBytes) {
			if (page == nullptr || page->stamp != writer.stamp()) {
				return;
			}
			const auto more = static_cast<std::int64_t>(sizeof(Page)) + heapBytes(page->held) - page->bytes;
			page->bytes += more;
			page->ledger->bytes.fetch_add(more, std::memory_order_relaxed);
			writer.noteHeld(more);
		}
		bool isBy(const ShareWriter& writer) const { return page != nullptr && page->stamp == writer.stamp(); }

		// Becomes another's, which made it.
		void adopt(const SharedPage& other, ShareWriter& writer) {
			if (writer.isSealed()) {
				throw std::logic_error("SharedPage: a version that was handed on is written to");
			}
			writer.noteHeld(other.bytes() - bytes());
			*this = other;
		}

		void reset(ShareWriter& writer) {
			writer.noteHeld(-bytes());
			letGo();
			page = nullptr;
		}

	  private:
		struct Page {
			std::atomic<std::uint32_t> readers = 1;
			std::uint64_t			   stamp = ShareWriter::kBlankStamp;
			std::int64_t			   bytes = 0;
			ShareLedger*			   ledger = nullptr; // which every mesh that can hold the page keeps
			Held					   held;

			explicit Page(const Held& from)
				: held(from) {}
			Page(const Page&) = delete;
			Page& operator=(const Page&) = delete;
			~Page() {
				if (ledger != nullptr) {
					ledger->bytes.fetch_sub(bytes, std::memory_order_relaxed);
				}
			}
		};

		explicit SharedPage(Page* page)
			: page(page) {}

		template <typename Make>
		void replace(ShareWriter& writer, const Make& make) {
			if (writer.isSealed()) {
				throw std::logic_error("SharedPage: a version that was handed on is written to");
			}
			const prototype::Clock::time_point begun = prototype::Clock::now();
			const prototype::CountAllocations  counted;
			Page* const						   made = make();
			made->stamp = writer.stamp();
			made->bytes = counted.bytes();
			made->ledger = writer.sharedLedger().get();
			made->ledger->bytes.fetch_add(made->bytes, std::memory_order_relaxed);
			writer.noteMade(made->bytes, bytes(), begun);
			letGo();
			page = made;
		}

		void letGo() {
			if (page != nullptr && page->readers.fetch_sub(1, std::memory_order_acq_rel) == 1) {
				delete page;
			}
		}

		Page* page = nullptr;
	};

	// An array by id in shared pages, in a tree of two levels under a list of its branches. Copying it for the next version
	// copies the list alone: one pointer for every 64 leaves.
	//
	// Reading is const and changing goes through write(), so that the compiler finds a change that would have reached an older
	// version. A reference from either is good until the next write of the same leaf by a version that hasn't written it yet.
	//
	// What was never written reads as `fill`, and takes no room.
	template <typename Value, std::size_t kLeafSize>
	class SharedVector {
		static_assert(std::has_single_bit(kLeafSize));

		static constexpr std::size_t kLeaves = 64;
		static constexpr int		 kLeafShift = std::countr_zero(kLeafSize);
		static constexpr int		 kBranchShift = kLeafShift + std::countr_zero(kLeaves);

		using Leaf = std::array<Value, kLeafSize>;
		using Branch = std::array<SharedPage<Leaf>, kLeaves>;

		static std::size_t leafOf(std::size_t at) { return (at >> kLeafShift) & (kLeaves - 1); }
		static std::size_t slotOf(std::size_t at) { return at & (kLeafSize - 1); }

	  public:
		SharedVector(ShareWriter& writer, const Value& fill)
			: writer(&writer),
			  blankLeaf(SharedPage<Leaf>::blank(leafOfAll(fill))) {
			Branch branch;
			branch.fill(blankLeaf);
			blankBranch = SharedPage<Branch>::blank(branch);
		}
		SharedVector(const SharedVector& other, const Carry& carry)
			: writer(&carry.writer),
			  blankLeaf(other.blankLeaf),
			  blankBranch(other.blankBranch),
			  branches(other.branches),
			  count(other.count) {
			if (!carry.isDeep) {
				return;
			}
			for (SharedPage<Branch>& branch : branches) {
				if (branch == blankBranch) {
					continue;
				}
				for (SharedPage<Leaf>& leaf : branch.write(*writer)) {
					if (leaf != blankLeaf) {
						leaf.write(*writer);
					}
				}
			}
		}
		SharedVector(const SharedVector&) = delete;
		SharedVector& operator=(const SharedVector&) = delete;
		SharedVector(SharedVector&&) noexcept = default;
		SharedVector& operator=(SharedVector&&) noexcept = default;
		~SharedVector() = default;

		std::size_t	 size() const { return count; }
		bool		 empty() const { return count == 0; }
		const Value& operator[](std::size_t at) const { return (*(*branches[at >> kBranchShift])[leafOf(at)])[slotOf(at)]; }
		// The same for any id at all.
		const Value& valueAt(std::size_t at) const { return at >> kBranchShift < branches.size() ? (*this)[at] : (*blankLeaf)[0]; }
		const Value& back() const { return (*this)[count - 1]; }

		Value& write(std::size_t at) {
			assert(at < count);
			return branches[at >> kBranchShift].write(*writer)[leafOf(at)].write(*writer)[slotOf(at)];
		}

		void growTo(std::size_t size) {
			while (branches.size() << kBranchShift < size) {
				branches.push_back(blankBranch);
			}
			count = std::max(count, size);
		}
		// To change one that may be past the end.
		Value& make(std::size_t at) {
			growTo(at + 1);
			return write(at);
		}
		void push_back(const Value& value) { make(count) = value; }
		void pop_back() { --count; }

		void clear() {
			for (const SharedPage<Branch>& branch : branches) {
				writer->noteHeld(-bytesUnder(branch));
			}
			branches.clear();
			count = 0;
		}

		// Calls `visit` with each id whose value isn't what it is in `base`, a version this one was made from. Looks only into
		// pages that aren't shared.
		template <typename Same, typename Visit>
		void eachChangedSince(const SharedVector& base, const Same& same, const Visit& visit) const {
			for (std::size_t at = 0; at < branches.size(); ++at) {
				const SharedPage<Branch>& now = branches[at];
				const SharedPage<Branch>& before = base.branchAt(at);
				if (now == before) {
					continue;
				}
				for (std::size_t leaf = 0; leaf < kLeaves; ++leaf) {
					if ((*now)[leaf] == (*before)[leaf]) {
						continue;
					}
					for (std::size_t slot = 0; slot < kLeafSize; ++slot) {
						if (!same((*(*now)[leaf])[slot], (*(*before)[leaf])[slot])) {
							visit((at << kBranchShift) + (leaf << kLeafShift) + slot);
						}
					}
				}
			}
		}

		// Adds the pages this one has instead of those of `base`, which it was made from.
		void countCopied(const SharedVector& base, CopiedPages& copied) const {
			for (std::size_t at = 0; at < std::min(branches.size(), base.branches.size()); ++at) {
				const SharedPage<Branch>& now = branches[at];
				const SharedPage<Branch>& before = base.branches[at];
				if (now == before || before == base.blankBranch) {
					continue;
				}
				++copied.branches;
				copied.branchBytes += now.bytes();
				for (std::size_t leaf = 0; leaf < kLeaves; ++leaf) {
					if ((*now)[leaf] != (*before)[leaf] && (*before)[leaf] != base.blankLeaf) {
						++copied.leaves;
						copied.leafBytes += (*now)[leaf].bytes();
					}
				}
			}
		}

		// Makes the changes here that `next` has made to `base`. Not where this one has changed any of it since.
		void copyChanges(const SharedVector& base, const SharedVector& next) {
			const auto isSame = [](const Value& one, const Value& other) {
				return one == other;
			};
			next.eachChangedSince(base, isSame, [&](std::size_t at) { make(at) = next[at]; });
			growTo(next.count);
			count = next.count;
		}

		// SharedPage::recount for each leaf this version has made, with `heapBytes` of one value.
		template <typename HeapBytes>
		void recount(const HeapBytes& heapBytes) {
			const auto ofLeaf = [&heapBytes](const Leaf& leaf) {
				std::int64_t bytes = 0;
				for (const Value& value : leaf) {
					bytes += heapBytes(value);
				}
				return bytes;
			};
			eachLeafMade([&](SharedPage<Leaf>& leaf) { leaf.recount(*writer, ofLeaf); });
		}
		// Calls `visit` with each value on a leaf this version has made, to change.
		template <typename Visit>
		void eachOnOwnLeaves(const Visit& visit) {
			eachLeafMade([&](SharedPage<Leaf>& leaf) { std::ranges::for_each(leaf.write(*writer), visit); });
		}

		// For whoever reads much. Good until the vector grows.
		class Reader {
		  public:
			Reader() = default;
			explicit Reader(const SharedVector& of)
				: branches(of.branches.data()) {}

			const Value& operator[](std::size_t at) const { return (*(*branches[at >> kBranchShift])[leafOf(at)])[slotOf(at)]; }

		  private:
			const SharedPage<Branch>* branches = nullptr;
		};

	  private:
		template <typename Visit>
		void eachLeafMade(const Visit& visit) {
			for (SharedPage<Branch>& branch : branches) {
				if (!branch.isBy(*writer)) {
					continue;
				}
				for (SharedPage<Leaf>& leaf : branch.write(*writer)) {
					if (leaf.isBy(*writer)) {
						visit(leaf);
					}
				}
			}
		}

		static Leaf leafOfAll(const Value& fill) {
			if constexpr (std::is_default_constructible_v<Value>) {
				Leaf leaf{};
				leaf.fill(fill);
				return leaf;
			} else {
				return [&fill]<std::size_t... kSlot>(std::index_sequence<kSlot...>) {
					return Leaf{((void)kSlot, fill)...};
				}(std::make_index_sequence<kLeafSize>{});
			}
		}

		const SharedPage<Branch>& branchAt(std::size_t at) const { return at < branches.size() ? branches[at] : blankBranch; }

		static std::int64_t bytesUnder(const SharedPage<Branch>& branch) {
			std::int64_t bytes = branch.bytes();
			for (const SharedPage<Leaf>& leaf : *branch) {
				bytes += leaf.bytes();
			}
			return bytes;
		}

		ShareWriter*					writer;
		SharedPage<Leaf>				blankLeaf;
		SharedPage<Branch>				blankBranch;
		std::vector<SharedPage<Branch>> branches;
		std::size_t						count = 0;
	};

} // namespace geometry::globe
