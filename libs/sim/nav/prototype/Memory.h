#pragma once

#include <cstdint>

namespace prototype {

	// Counts the bytes the calling thread allocates while it lives. Memory.cpp replaces the program's operator new for it. Put
	// one round a deep copy to learn how large something is, or round copying on write to learn what it copied.
	class CountAllocations {
	  public:
		CountAllocations();
		~CountAllocations();
		CountAllocations(const CountAllocations&) = delete;
		CountAllocations& operator=(const CountAllocations&) = delete;

		std::int64_t bytes() const;

	  private:
		std::int64_t before;
	};

	// Private bytes of the whole process.
	std::int64_t processBytes();

} // namespace prototype
