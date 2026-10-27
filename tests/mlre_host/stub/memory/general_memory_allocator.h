#pragma once
#include <cstdint>
#include <cstdlib>
struct GeneralMemoryAllocator {
	static GeneralMemoryAllocator& get() {
		static GeneralMemoryAllocator g;
		return g;
	}
	void* allocExternal(uint32_t n) { return malloc(n); }
	void deallocExternal(void* p) { free(p); }
};
