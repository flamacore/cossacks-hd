#include "coshd.h"

bool patch(uint32_t addr, const void* bytes, size_t n)
{
	DWORD old;
	if (!VirtualProtect((void*)addr, n, PAGE_EXECUTE_READWRITE, &old)) return false;
	memcpy((void*)addr, bytes, n);
	VirtualProtect((void*)addr, n, old, &old);
	FlushInstructionCache(GetCurrentProcess(), (void*)addr, n);
	return true;
}

void* hook(uint32_t addr, void* to, int len)
{
	static uint8_t* pool = (uint8_t*)VirtualAlloc(nullptr, 65536, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
	uint8_t* t = pool;
	pool += len + 5;
	memcpy(t, (void*)addr, len);
	t[len] = 0xe9;
	*(int32_t*)(t + len + 1) = int32_t(addr + len) - int32_t(t + len + 5);
	uint8_t j[16] = { 0xe9 };
	*(int32_t*)(j + 1) = int32_t(to) - int32_t(addr + 5);
	for (int i = 5; i < len; i++) j[i] = 0x90;
	patch(addr, j, len);
	return t;
}

void iat(uint32_t slot, void* to, void** old)
{
	if (old) *old = at<void*>(slot);
	patch(slot, &to, 4);
}
