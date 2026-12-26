// Steel Blades d3d8.dll: Direct3D 8 shader declarations and byte code on Direct3D 9.
//
// Direct3D 8 binds vertex data to shader input registers through a token "declaration";
// Direct3D 9 uses vertex elements with semantics plus dcl instructions inside the shader.
// Input register n gets the fixed semantic Direct3D 8 used for the fixed-function pipeline
// (v0 position, v3 normal, v5 diffuse, v7.. texture coordinates, ...), and matching dcl
// instructions are inserted into the shader, so both ways of drawing keep working.
#include "d3d8impl.h"
#include <string>

namespace
{
struct Semantic
{
    BYTE usage;
    BYTE index;
};

constexpr Semantic kRegisterSemantic[17] = {
    {D3DDECLUSAGE_POSITION, 0}, {D3DDECLUSAGE_BLENDWEIGHT, 0}, {D3DDECLUSAGE_BLENDINDICES, 0},
    {D3DDECLUSAGE_NORMAL, 0}, {D3DDECLUSAGE_PSIZE, 0}, {D3DDECLUSAGE_COLOR, 0}, {D3DDECLUSAGE_COLOR, 1},
    {D3DDECLUSAGE_TEXCOORD, 0}, {D3DDECLUSAGE_TEXCOORD, 1}, {D3DDECLUSAGE_TEXCOORD, 2},
    {D3DDECLUSAGE_TEXCOORD, 3}, {D3DDECLUSAGE_TEXCOORD, 4}, {D3DDECLUSAGE_TEXCOORD, 5},
    {D3DDECLUSAGE_TEXCOORD, 6}, {D3DDECLUSAGE_TEXCOORD, 7}, {D3DDECLUSAGE_POSITION, 1},
    {D3DDECLUSAGE_NORMAL, 1},
};

Semantic SemanticOf(DWORD reg)
{
    return reg < 17 ? kRegisterSemantic[reg] : Semantic{D3DDECLUSAGE_TEXCOORD, (BYTE)reg};
}

// With a vertex shader the semantics only connect declaration and dcl instructions, so every
// input except v0 gets a neutral TEXCOORD semantic. The fixed-function names (COLOR, PSIZE,
// BLENDINDICES, ...) are not neutral: drivers may treat such inputs as colors or point sizes,
// which broke e.g. the name-plate texture coordinates on the jerseys (v5 = COLOR0 as FLOAT2).
Semantic ShaderSemanticOf(DWORD reg)
{
    return reg == 0 ? Semantic{D3DDECLUSAGE_POSITION, 0} : Semantic{D3DDECLUSAGE_TEXCOORD, (BYTE)(reg - 1)};
}

UINT TypeSize(DWORD type)
{
    switch (type)
    {
    case 0: return 4;   // FLOAT1
    case 1: return 8;   // FLOAT2
    case 2: return 12;  // FLOAT3
    case 3: return 16;  // FLOAT4
    case 4: return 4;   // D3DCOLOR
    case 5: return 4;   // UBYTE4
    case 6: return 4;   // SHORT2
    case 7: return 8;   // SHORT4
    default: return 0;
    }
}

// Direct3D 8 declaration token types (bits 29..31)
enum : DWORD { TokNop = 0, TokStream = 1, TokStreamData = 2, TokTessellator = 3, TokConstMem = 4, TokExt = 5, TokEnd = 7 };
// STEELBLADES_DUMP_SHADERS=<dir>: every shader the game creates is written there as Direct3D 9
// byte code (after translation), for offline disassembly.
int DumpShader(const char* kind, const std::vector<DWORD>& code, const std::vector<D3DVERTEXELEMENT9>* elements)
{
    static char dir[MAX_PATH] = {1};
    static LONG n = 0;
    LONG id = InterlockedIncrement(&n);
    if (dir[0] == 1 && !GetEnvironmentVariableA("STEELBLADES_DUMP_SHADERS", dir, MAX_PATH)) dir[0] = 0;
    if (!dir[0]) return id;
    char path[MAX_PATH];
    sprintf_s(path, "%s\\%s%03ld.bin", dir, kind, id);
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") == 0 && f)
    {
        fwrite(code.data(), 4, code.size(), f);
        fclose(f);
    }
    if (elements)
    {
        strcat_s(path, ".decl.txt");
        if (fopen_s(&f, path, "w") == 0 && f)
        {
            for (auto& e : *elements)
                if (e.Stream != 0xFF) fprintf(f, "stream %u offset %u type %u usage %u/%u\n", e.Stream, e.Offset, e.Type, e.Usage, e.UsageIndex);
            fclose(f);
        }
    }
    return id;
}
}  // namespace

size_t TokenCount(const DWORD* t, bool isDeclaration)
{
    if (!t) return 0;
    size_t i = 0;
    if (isDeclaration)
    {
        for (;;)
        {
            DWORD tok = t[i];
            if (tok == 0xFFFFFFFF) return i + 1;
            DWORD type = tok >> 29;
            if (type == TokConstMem) i += 1 + ((tok >> 25) & 0xF) * 4;
            else if (type == TokExt) i += 1 + ((tok >> 24) & 0x1F);
            else i += 1;
        }
    }
    i = 1;  // version token
    for (;;)
    {
        DWORD tok = t[i];
        if (tok == 0x0000FFFF) return i + 1;
        if ((tok & 0xFFFF) == 0xFFFE) i += 1 + ((tok >> 16) & 0x7FFF);  // comment block
        else i += 1;
    }
}

HRESULT BuildVertexShader(IDirect3DDevice9* dev, const DWORD* decl, const DWORD* function, VertexShader8& out)
{
    size_t declLen = TokenCount(decl, true);
    out.declaration.assign(decl, decl + declLen);

    std::vector<D3DVERTEXELEMENT9> elements;
    std::vector<DWORD> inputRegs;
    WORD stream = 0;
    WORD offset = 0;
    for (size_t i = 0; i < declLen;)
    {
        DWORD tok = decl[i];
        DWORD type = tok >> 29;
        if (tok == 0xFFFFFFFF) break;
        switch (type)
        {
        case TokStream:
            if (tok & 0x10000000) Log("vertex declaration: tessellator stream ignored");
            stream = (WORD)(tok & 0xF);
            offset = 0;
            i++;
            break;
        case TokStreamData:
            if (tok & 0x10000000)  // D3DVSD_SKIP(count)
            {
                offset = (WORD)(offset + ((tok >> 16) & 0xF) * 4);
            }
            else
            {
                DWORD reg = tok & 0x1F, dtype = (tok >> 16) & 0xF;
                Semantic s = function ? ShaderSemanticOf(reg) : SemanticOf(reg);
                elements.push_back({stream, offset, (BYTE)dtype, D3DDECLMETHOD_DEFAULT, s.usage, s.index});
                inputRegs.push_back(reg);
                offset = (WORD)(offset + TypeSize(dtype));
            }
            i++;
            break;
        case TokConstMem: {
            DWORD count = (tok >> 25) & 0xF, addr = tok & 0x7F;
            out.constants.emplace_back(addr, std::vector<float>(reinterpret_cast<const float*>(decl + i + 1),
                                                                reinterpret_cast<const float*>(decl + i + 1 + count * 4)));
            i += 1 + count * 4;
            break;
        }
        case TokExt:
            i += 1 + ((tok >> 24) & 0x1F);
            break;
        case TokTessellator:
            Log("vertex declaration: tessellator token %08lx ignored", tok);
            i++;
            break;
        default:
            i++;
            break;
        }
    }
    elements.push_back(D3DDECL_END());
    HRESULT hr = dev->CreateVertexDeclaration(elements.data(), &out.decl9);
    if (FAILED(hr))
    {
        Log("CreateVertexDeclaration failed %08lx (%u elements)", hr, (unsigned)elements.size() - 1);
        return hr;
    }
    if (!function) return D3D_OK;  // fixed-function pipeline with a declaration

    size_t fnLen = TokenCount(function, false);
    out.function.assign(function, function + fnLen);

    // Version: Direct3D 9 knows vs_1_1 as the lowest vertex shader model.
    std::vector<DWORD> code;
    code.reserve(fnLen + inputRegs.size() * 3);
    code.push_back(function[0] == 0xFFFE0100 ? 0xFFFE0101 : function[0]);
    for (DWORD reg : inputRegs)
    {
        Semantic s = ShaderSemanticOf(reg);
        code.push_back(0x0000001F);                                  // dcl
        code.push_back(0x80000000u | s.usage | ((DWORD)s.index << 16));
        code.push_back(0x900F0000u | reg);                           // v<reg>, mask xyzw
    }
    size_t bodyStart = code.size();
    code.insert(code.end(), function + 1, function + fnLen);
    // Scalar instructions: Direct3D 8 used the .w component when the source had no replicate
    // swizzle; Direct3D 9 requires one explicitly.
    for (size_t i = bodyStart; i < code.size();)
    {
        DWORD tok = code[i];
        if (tok == 0x0000FFFF) break;
        if ((tok & 0xFFFF) == 0xFFFE)
        {
            i += 1 + ((tok >> 16) & 0x7FFF);
            continue;
        }
        DWORD op = tok & 0xFFFF;
        size_t params = 0;
        while (i + 1 + params < code.size() && (code[i + 1 + params] & 0x80000000)) params++;
        bool scalar = op == 0x06 || op == 0x07 || op == 0x0E || op == 0x0F || op == 0x4E || op == 0x4F;
        if (scalar && params >= 2)
        {
            DWORD& src = code[i + 2];
            if (((src >> 16) & 0xFF) == 0xE4) src = (src & ~0x00FF0000u) | 0x00FF0000u;
        }
        i += 1 + params;
    }
    out.id = DumpShader("vs", code, &elements);
    hr = dev->CreateVertexShader(code.data(), &out.vs9);
    if (FAILED(hr))
    {
        Log("CreateVertexShader failed %08lx (version %08lx, %u tokens)", hr, function[0], (unsigned)fnLen);
        std::string line;
        for (size_t i = 0; i < code.size(); i++)
        {
            char t[12];
            sprintf_s(t, "%08lx ", code[i]);
            line += t;
            if (i % 12 == 11 || i + 1 == code.size())
            {
                Log("  vs %s", line.c_str());
                line.clear();
            }
        }
        for (auto& e : elements) Log("  decl stream %u offset %u type %u usage %u/%u", e.Stream, e.Offset, e.Type, e.Usage, e.UsageIndex);
    }
    return hr;
}

HRESULT BuildPixelShader(IDirect3DDevice9* dev, const DWORD* function, PixelShader8& out)
{
    size_t len = TokenCount(function, false);
    out.function.assign(function, function + len);
    // Direct3D 9 rejects ps.1.0; ps.1.1 has the same instructions and registers.
    std::vector<DWORD> code(function, function + len);
    if (code[0] == 0xFFFF0100) code[0] = 0xFFFF0101;
    out.id = DumpShader("ps", code, nullptr);
    HRESULT hr = dev->CreatePixelShader(code.data(), &out.ps9);
    if (FAILED(hr)) Log("CreatePixelShader failed %08lx (version %08lx, %u tokens)", hr, function[0], (unsigned)len);
    return hr;
}
