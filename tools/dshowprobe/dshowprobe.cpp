// Plays a video through DirectShow the way NHL 2004's movie control does and reports
// whether playback completes. Usage: dshowprobe <video> <absolute output file>
#include <windows.h>
#include <dshow.h>
#include <stdio.h>

static FILE* out;

static void ListFilters(IGraphBuilder* graph)
{
    IEnumFilters* en = nullptr;
    if (FAILED(graph->EnumFilters(&en))) return;
    IBaseFilter* f;
    while (en->Next(1, &f, nullptr) == S_OK)
    {
        FILTER_INFO fi = {};
        f->QueryFilterInfo(&fi);
        CLSID clsid = {};
        f->GetClassID(&clsid);
        wchar_t id[64];
        StringFromGUID2(clsid, id, 64);
        fprintf(out, "  filter: %ls %ls\n", fi.achName, id);
        if (fi.pGraph) fi.pGraph->Release();
        f->Release();
    }
    en->Release();
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 3) return 2;
    if (_wfopen_s(&out, argv[2], L"w") != 0) return 3;
    CoInitialize(nullptr);
    IGraphBuilder* graph = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FilterGraph, nullptr, CLSCTX_INPROC_SERVER, IID_IGraphBuilder, (void**)&graph);
    fprintf(out, "FilterGraph %08lx\n", hr);
    if (FAILED(hr)) return 1;
    hr = graph->RenderFile(argv[1], nullptr);
    fprintf(out, "RenderFile %08lx\n", hr);
    ListFilters(graph);

    IMediaControl* control = nullptr;
    IMediaEventEx* events = nullptr;
    IMediaSeeking* seeking = nullptr;
    graph->QueryInterface(IID_IMediaControl, (void**)&control);
    graph->QueryInterface(IID_IMediaEventEx, (void**)&events);
    graph->QueryInterface(IID_IMediaSeeking, (void**)&seeking);
    LONGLONG duration = 0;
    if (seeking) seeking->GetDuration(&duration);
    fprintf(out, "duration %.2fs\n", duration / 1e7);

    DWORD start = GetTickCount();
    hr = control->Run();
    fprintf(out, "Run %08lx\n", hr);
    OAFilterState state = 0;
    hr = control->GetState(2000, &state);
    fprintf(out, "GetState %08lx state %ld\n", hr, state);

    bool complete = false;
    while (!complete && GetTickCount() - start < 30000)
    {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        long code;
        LONG_PTR p1, p2;
        while (events->GetEvent(&code, &p1, &p2, 0) == S_OK)
        {
            fprintf(out, "event %ld (%Id, %Id) at %.2fs\n", code, p1, p2, (GetTickCount() - start) / 1000.0);
            if (code == EC_COMPLETE || code == EC_USERABORT || code == EC_ERRORABORT) complete = true;
            events->FreeEventParams(code, p1, p2);
        }
        Sleep(20);
    }
    LONGLONG pos = 0;
    if (seeking) seeking->GetCurrentPosition(&pos);
    fprintf(out, "%s after %.2fs, position %.2fs\n", complete ? "completed" : "NOT completed", (GetTickCount() - start) / 1000.0, pos / 1e7);
    control->Stop();
    fclose(out);
    return complete ? 0 : 1;
}
