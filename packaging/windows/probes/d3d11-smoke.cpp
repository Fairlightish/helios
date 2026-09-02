#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <cstdio>
#include <cwchar>

static bool wait_for_event(ID3D11DeviceContext *context, ID3D11Query *event_query) {
    const ULONGLONG deadline = GetTickCount64() + 5000;
    while (GetTickCount64() < deadline) {
        BOOL complete = FALSE;
        const HRESULT hr = context->GetData(event_query, &complete, sizeof(complete), 0);
        if (FAILED(hr)) {
            std::fprintf(stderr, "Event query failed: 0x%08lx\n", static_cast<unsigned long>(hr));
            return false;
        }
        if (hr == S_OK && complete) return true;
        Sleep(1);
    }
    std::fprintf(stderr, "Timed out waiting for event query.\n");
    return false;
}

int wmain() {
    IDXGIFactory1 *factory = nullptr;
    HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory));
    if (FAILED(hr)) {
        std::fprintf(stderr, "CreateDXGIFactory1 failed: 0x%08lx\n", static_cast<unsigned long>(hr));
        return 1;
    }
    IDXGIAdapter1 *helios = nullptr;
    for (UINT index = 0; ; ++index) {
        IDXGIAdapter1 *adapter = nullptr;
        if (factory->EnumAdapters1(index, &adapter) == DXGI_ERROR_NOT_FOUND) break;
        DXGI_ADAPTER_DESC1 description = {};
        adapter->GetDesc1(&description);
        std::wprintf(L"DXGI adapter %u: %ls\n", index, description.Description);
        if (std::wcsstr(description.Description, L"Helios")) {
            helios = adapter;
            break;
        }
        adapter->Release();
    }
    if (!helios) {
        factory->Release();
        std::fprintf(stderr, "Helios DXGI adapter was not found.\n");
        return 2;
    }
    ID3D11Device *device = nullptr;
    ID3D11DeviceContext *context = nullptr;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_9_1;
    hr = D3D11CreateDevice(helios, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
                           D3D11_SDK_VERSION, &device, &level, &context);
    if (FAILED(hr)) {
        std::fprintf(stderr, "D3D11CreateDevice on Helios failed: 0x%08lx\n", static_cast<unsigned long>(hr));
        helios->Release();
        factory->Release();
        return 3;
    }
    std::printf("Direct3D 11 device created on Helios; feature level 0x%x.\n", level);

    D3D11_QUERY_DESC query_description = {};
    ID3D11Query *disjoint_query = nullptr;
    ID3D11Query *timestamp_query = nullptr;
    ID3D11Query *event_query = nullptr;

    query_description.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
    hr = device->CreateQuery(&query_description, &disjoint_query);
    query_description.Query = D3D11_QUERY_TIMESTAMP;
    if (SUCCEEDED(hr)) hr = device->CreateQuery(&query_description, &timestamp_query);
    query_description.Query = D3D11_QUERY_EVENT;
    if (SUCCEEDED(hr)) hr = device->CreateQuery(&query_description, &event_query);
    if (FAILED(hr)) {
        std::fprintf(stderr, "Creating timestamp-calibration queries failed: 0x%08lx\n",
                     static_cast<unsigned long>(hr));
        if (event_query) event_query->Release();
        if (timestamp_query) timestamp_query->Release();
        if (disjoint_query) disjoint_query->Release();
        context->Release();
        device->Release();
        helios->Release();
        factory->Release();
        return 4;
    }

    bool calibration_ok = false;
    for (UINT attempt = 0; attempt < 10 && !calibration_ok; ++attempt) {
        context->Begin(disjoint_query);
        context->End(timestamp_query);
        context->End(disjoint_query);
        context->End(event_query);
        context->Flush();

        if (!wait_for_event(context, event_query)) break;

        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint = {};
        UINT64 timestamp = 0;
        const HRESULT disjoint_hr = context->GetData(
            disjoint_query, &disjoint, sizeof(disjoint), 0);
        const HRESULT timestamp_hr = context->GetData(
            timestamp_query, &timestamp, sizeof(timestamp), 0);
        std::printf(
            "Timestamp calibration attempt %u: disjoint_hr=0x%08lx, "
            "timestamp_hr=0x%08lx, frequency=%llu, disjoint=%d, timestamp=%llu.\n",
            attempt + 1,
            static_cast<unsigned long>(disjoint_hr),
            static_cast<unsigned long>(timestamp_hr),
            static_cast<unsigned long long>(disjoint.Frequency),
            static_cast<int>(disjoint.Disjoint),
            static_cast<unsigned long long>(timestamp));
        calibration_ok = disjoint_hr == S_OK && timestamp_hr == S_OK
            && disjoint.Frequency != 0 && !disjoint.Disjoint && timestamp != 0;
    }

    event_query->Release();
    timestamp_query->Release();
    disjoint_query->Release();
    if (!calibration_ok) {
        std::fprintf(stderr, "UE-style timestamp calibration failed after 10 attempts.\n");
        context->Release();
        device->Release();
        helios->Release();
        factory->Release();
        return 5;
    }
    std::printf("UE-style timestamp calibration passed.\n");

    context->Release();
    device->Release();
    helios->Release();
    factory->Release();
    return 0;
}
