#pragma once
#include <Windows.h>
#include <cstdint>
#include <cstdio>

// The registers of a fault as log text. talkhardjmb's two crashes, issue #256,
// were narrowed to one count held in rdi, and the log gave only the address.
namespace ml::fault
{
    struct Reg { const char* name; uint64_t value; };

    constexpr int kRegs = 16;
    inline void Registers(const CONTEXT& c, Reg (&r)[kRegs])
    {
        const Reg all[kRegs] = {
            { "rax", c.Rax }, { "rbx", c.Rbx }, { "rcx", c.Rcx }, { "rdx", c.Rdx },
            { "rsi", c.Rsi }, { "rdi", c.Rdi }, { "rbp", c.Rbp }, { "rsp", c.Rsp },
            { "r8", c.R8 },   { "r9", c.R9 },   { "r10", c.R10 }, { "r11", c.R11 },
            { "r12", c.R12 }, { "r13", c.R13 }, { "r14", c.R14 }, { "r15", c.R15 } };
        for (int i = 0; i < kRegs; ++i) r[i] = all[i];
    }

    inline void FormatRegisters(const CONTEXT& c, char* out, size_t cap)
    {
        Reg r[kRegs]; Registers(c, r);
        size_t w = 0;
        if (cap) out[0] = 0;
        for (int i = 0; i < kRegs && w + 24 < cap; ++i)
            w += snprintf(out + w, cap - w, i ? " %s %llX" : "%s %llX", r[i].name, static_cast<unsigned long long>(r[i].value));
    }

    // The 32 bytes each register points at. ReadProcessMemory refuses a bad
    // address with a return value, so this raises no fault of its own inside
    // the handler. A register that points at nothing readable is left out.
    inline void FormatPointed(const CONTEXT& c, char* out, size_t cap)
    {
        Reg r[kRegs]; Registers(c, r);
        size_t w = 0;
        if (cap) out[0] = 0;
        for (int i = 0; i < kRegs && w + 84 < cap; ++i)
        {
            uint8_t b[32]; SIZE_T got = 0;
            if (r[i].value < 0x10000 ||
                !ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(r[i].value), b, sizeof b, &got) || got != sizeof b)
                continue;
            w += snprintf(out + w, cap - w, w ? " | %s" : "%s", r[i].name);
            for (int k = 0; k < 32; ++k) w += snprintf(out + w, cap - w, k % 8 ? "%02X" : " %02X", b[k]);
        }
    }
}
