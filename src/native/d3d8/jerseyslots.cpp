// Steel Blades d3d8.dll: up to 15 jerseys per team (NHL 2004 had at most 10 files per team).
//
// The game names a jersey's files by one number, team art number * 10 + variant (uni%04d.viv in
// gamedata\jerseys.viv, torf%04d.gif for the menu preview), so variant 10 of a team would be variant 0
// of the next. The chosen variant itself is a 4-bit field (0-15) and a team's count (STEA JRSY) has 4 bits
// too. Variants 10-14 get numbers of their own instead: 1000 + art * 5 + (variant - 10) (art < 100 for the
// licensed teams, so 1000-1499; created teams, art >= 100, keep the game's numbers). Variants 0-9 keep
// theirs, so saved games and the game's own files are unchanged. JerseyImport writes the files under these
// numbers (JerseyImport.FileNumber).
//
// Two places compute the number:
//  - 0x55FFB0 (side, &number, &custom): the number of a side's jersey, for the match (callers 0x558199,
//    0x5581AA, 0x5A5DB9, 0x5A5DCA): lea esi,[eax+eax*4] / lea ecx,[ecx+esi*2] at 0x55FFDE (eax art,
//    ecx variant); the flags of "cmp eax, 0x64" before it are used after it.
//  - 0x45D726 the menu's preview list (oGameData.GetJerseyLogos): lea eax,[eax+eax*4] / lea ecx,[ebp+eax*2]
//    at 0x45D72C (eax art, ebp variant).
#include "d3d8impl.h"

namespace
{
bool PatchBytes(DWORD address, const BYTE* expected, const BYTE* replacement, size_t len, const char* name)
{
    auto* code = reinterpret_cast<BYTE*>(static_cast<UINT_PTR>(address));
    if (memcmp(code, expected, len) != 0)
    {
        Log("patch %s: unexpected code at %08lx, not applied", name, address);
        return false;
    }
    DWORD old;
    VirtualProtect(code, len, PAGE_EXECUTE_READWRITE, &old);
    memcpy(code, replacement, len);
    VirtualProtect(code, len, old, &old);
    FlushInstructionCache(GetCurrentProcess(), code, len);
    return true;
}

// in: eax art, ecx variant. out: esi art*5, ecx number. Flags kept.
__declspec(naked) void MatchNumberStub()
{
    __asm {
        pushfd
        lea esi, [eax + eax * 4]
        cmp ecx, 10
        jb old_number
        cmp eax, 100
        jae old_number
        lea ecx, [ecx + esi + 1000 - 10]
        popfd
        ret
    old_number:
        lea ecx, [ecx + esi * 2]
        popfd
        ret
    }
}

// in: eax art, ebp variant. out: eax art*5, ecx number. Flags kept.
__declspec(naked) void PreviewNumberStub()
{
    __asm {
        pushfd
        cmp ebp, 10
        jb old_number
        cmp eax, 100
        jae old_number
        lea eax, [eax + eax * 4]
        lea ecx, [ebp + eax + 1000 - 10]
        popfd
        ret
    old_number:
        lea eax, [eax + eax * 4]
        lea ecx, [ebp + eax * 2]
        popfd
        ret
    }
}

bool PatchCallSite(DWORD at, const BYTE* expected, size_t len, void* stub, const char* name)
{
    BYTE code[8] = {0xE8};
    *reinterpret_cast<INT32*>(code + 1) = static_cast<INT32>(reinterpret_cast<BYTE*>(stub) - reinterpret_cast<BYTE*>(static_cast<UINT_PTR>(at + 5)));
    for (size_t i = 5; i < len; i++) code[i] = 0x90;
    return PatchBytes(at, expected, code, len, name);
}
}  // namespace

void InstallJerseySlots()
{
    static const BYTE match[] = {0x8D, 0x34, 0x80, 0x8D, 0x0C, 0x71};
    static const BYTE preview[] = {0x8D, 0x04, 0x80, 0x8D, 0x4C, 0x45, 0x00};
    bool a = PatchCallSite(0x55FFDE, match, sizeof match, reinterpret_cast<void*>(&MatchNumberStub), "jersey slots (match)");
    bool b = PatchCallSite(0x45D72C, preview, sizeof preview, reinterpret_cast<void*>(&PreviewNumberStub), "jersey slots (menu)");
    Log("jersey slots: up to 15 per team %s", a && b ? "on" : "NOT on");
}
