#pragma once
#include <cstdint>
#include <cstdlib>
struct GeneralMemoryAllocator {
	static GeneralMemoryAllocator& get() {
		static GeneralMemoryAllocator g;
		return g;
	}
	void* allocLowSpeed(uint32_t n) { return malloc(n); }
	void dealloc(void* p) { free(p); }
};
