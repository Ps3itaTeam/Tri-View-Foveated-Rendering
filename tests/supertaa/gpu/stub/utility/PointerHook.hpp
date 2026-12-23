// (for the tests) kananlib's PointerHook: another pointer in the place of one
#pragma once
#include <windows.h>
class PointerHook {
public:
    PointerHook(void** at, void* with) : m_at{at}, m_old{*at} { put(with); }
    virtual ~PointerHook() { put(m_old); }
private:
    void put(void* p) {
        DWORD old = 0;
        VirtualProtect(m_at, sizeof(void*), PAGE_EXECUTE_READWRITE, &old);
        *m_at = p;
        VirtualProtect(m_at, sizeof(void*), old, &old);
    }
    void** m_at;
    void* m_old;
};
