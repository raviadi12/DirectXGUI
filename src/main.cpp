#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <d3d11.h>
#include <dxgi.h>
#include <dwmapi.h>
#include <tchar.h>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <cctype>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

#include "TableData.h"
#include "UITheme.h"
#include "SocketClient.h"
#include "GraphRenderer.h"
#include "GpuSorter.h"
#include "GpuDataGen.h"
#include "GpuSearch.h"
#include "AsyncCsvLoader.h"
#include <psapi.h>
#pragma comment(lib, "psapi.lib")

static size_t GetProcessWorkingSetMB() {
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return pmc.WorkingSetSize / (1024 * 1024);
    }
    return 0;
}

// Forward declare message handler from imgui_impl_win32.cpp
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// Global DirectX 11 state
static ID3D11Device*            g_pd3dDevice = nullptr;
static ID3D11DeviceContext*     g_pd3dDeviceContext = nullptr;
static IDXGISwapChain*          g_pSwapChain = nullptr;
static ID3D11RenderTargetView*  g_mainRenderTargetView = nullptr;
static std::string              g_gpuAdapterName = "DirectX 11 Hardware";

static void CreateRenderTarget() {
    ID3D11Texture2D* pBackBuffer = nullptr;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    if (pBackBuffer) {
        g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
        pBackBuffer->Release();
    }
}

static void CleanupRenderTarget() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

static bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0, };
    
    IDXGIFactory* pFactory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory(IID_PPV_ARGS(&pFactory)))) {
        IDXGIAdapter* pAdapter = nullptr;
        if (SUCCEEDED(pFactory->EnumAdapters(0, &pAdapter))) {
            DXGI_ADAPTER_DESC desc;
            if (SUCCEEDED(pAdapter->GetDesc(&desc))) {
                char ch[128];
                char DefChar = ' ';
                WideCharToMultiByte(CP_ACP, 0, desc.Description, -1, ch, 128, &DefChar, NULL);
                g_gpuAdapterName = ch;
            }
            pAdapter->Release();
        }
        pFactory->Release();
    }

    HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags,
                                                featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain,
                                                &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED) {
        res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createDeviceFlags,
                                            featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &g_pSwapChain,
                                            &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    }
    if (res != S_OK) return false;

    CreateRenderTarget();
    return true;
}

static void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg) {
    case WM_SIZE:
        if (g_pd3dDevice != nullptr && wParam != SIZE_MINIMIZED) {
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0, (UINT)LOWORD(lParam), (UINT)HIWORD(lParam), DXGI_FORMAT_UNKNOWN, 0);
            CreateRenderTarget();
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU)
            return 0;
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

static void RenderStatusBadge(const std::string& status) {
    ImVec4 textColor;
    ImVec4 borderColor;
    std::string tag = "[" + status + "]";
    
    if (status == "Settled" || status == "Active" || status == "Healthy") {
        textColor = ImVec4(0.25f, 0.95f, 0.45f, 1.0f);
        borderColor = ImVec4(0.15f, 0.50f, 0.25f, 0.9f);
    } else if (status == "Pending" || status == "Authorized" || status == "Low Stock" || status == "On Leave" || status == "Surge") {
        textColor = ImVec4(1.00f, 0.75f, 0.18f, 1.0f);
        borderColor = ImVec4(0.55f, 0.40f, 0.10f, 0.9f);
    } else if (status == "Overstocked" || status == "Flexible" || status == "Volatile" || status == "Rebalancing") {
        textColor = ImVec4(0.18f, 0.82f, 1.00f, 1.0f);
        borderColor = ImVec4(0.10f, 0.45f, 0.55f, 0.9f);
    } else {
        textColor = ImVec4(1.00f, 0.35f, 0.35f, 1.0f);
        borderColor = ImVec4(0.60f, 0.18f, 0.18f, 0.9f);
    }

    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImVec2 textSize = ImGui::CalcTextSize(tag.c_str());
    ImVec2 boxSize(textSize.x + 8.0f, textSize.y + 3.0f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(pos, ImVec2(pos.x + boxSize.x, pos.y + boxSize.y), ImGui::GetColorU32(ImVec4(0.01f, 0.02f, 0.01f, 1.0f)), 0.0f);
    dl->AddRect(pos, ImVec2(pos.x + boxSize.x, pos.y + boxSize.y), ImGui::GetColorU32(borderColor), 0.0f);
    dl->AddText(ImVec2(pos.x + 4.0f, pos.y + 1.0f), ImGui::GetColorU32(textColor), tag.c_str());

    ImGui::Dummy(boxSize);
}

static bool SpawnLocalDbServer(int port = 9123, const std::string& password = "admin123") {
    STARTUPINFOA si{};
    PROCESS_INFORMATION pi{};
    si.cb = sizeof(si);

    std::string cmd = "bin\\db_server.exe -p " + std::to_string(port) + " -auth " + password + " -hz 30";
    char cmdBuf[512];
    strcpy_s(cmdBuf, cmd.c_str());

    BOOL res = CreateProcessA(nullptr, cmdBuf, nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, nullptr, &si, &pi);
    if (res) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return true;
    }
    return false;
}

static bool OpenFileDialog(HWND hWnd, std::string& outPath) {
    wchar_t szFile[MAX_PATH] = { 0 };
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hWnd;
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = sizeof(szFile) / sizeof(wchar_t);
    ofn.lpstrFilter = L"CSV Files (*.csv)\0*.csv\0Text Files (*.txt)\0*.txt\0All Files (*.*)\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFileTitle = nullptr;
    ofn.nMaxFileTitle = 0;
    ofn.lpstrInitialDir = nullptr;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameW(&ofn) == TRUE) {
        int size_needed = WideCharToMultiByte(CP_UTF8, 0, ofn.lpstrFile, -1, NULL, 0, NULL, NULL);
        if (size_needed > 0) {
            outPath.resize(size_needed - 1);
            WideCharToMultiByte(CP_UTF8, 0, ofn.lpstrFile, -1, &outPath[0], size_needed, NULL, NULL);
            return true;
        }
    }
    return false;
}

static void ExportToCSV(std::shared_ptr<DataTable> table, const std::string& filepath) {
    if (!table) return;
    std::ofstream file(filepath);
    if (!file.is_open()) return;

    for (size_t c = 0; c < table->columns.size(); ++c) {
        file << "\"" << table->columns[c].name << "\"";
        if (c + 1 < table->columns.size()) file << ",";
    }
    file << "\n";

    size_t count = table->GetRowCount();
    char cellBuf[256];
    for (size_t i = 0; i < count; ++i) {
        size_t rowIdx = table->GetRowIndex(i);
        for (size_t c = 0; c < table->columns.size(); ++c) {
            table->GetCellText(rowIdx, (int)c, cellBuf, sizeof(cellBuf));
            file << "\"" << cellBuf << "\"";
            if (c + 1 < table->columns.size()) file << ",";
        }
        file << "\n";
    }
    file.close();
}

enum class RightPaneView {
    TableView,
    GraphView2D,
    GraphView3D
};

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    WNDCLASSEXW wc = { sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L, hInstance, nullptr, nullptr, nullptr, nullptr, L"DirectX11TableViewer", nullptr };
    RegisterClassExW(&wc);

    HWND hWnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        L"TERM//DX11_REALTIME_TABLE_AND_3D_GRAPH_ENGINE",
        WS_OVERLAPPEDWINDOW,
        100, 100, 1440, 880,
        nullptr, nullptr, wc.hInstance, nullptr
    );

    BOOL darkMode = TRUE;
    DwmSetWindowAttribute(hWnd, 20, &darkMode, sizeof(darkMode));

    if (!CreateDeviceD3D(hWnd)) {
        CleanupDeviceD3D();
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    ShowWindow(hWnd, SW_SHOWDEFAULT);
    UpdateWindow(hWnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    UINT dpi = GetDpiForWindow(hWnd);
    if (dpi == 0) dpi = 96;
    float dpiScale = (float)dpi / 96.0f;

    ImFontConfig fontConfig;
    fontConfig.OversampleH = 3;
    fontConfig.OversampleV = 2;
    fontConfig.PixelSnapH = false;

    ImFont* mainFont = nullptr;
    const char* fontCandidates[] = {
        "C:\\Windows\\Fonts\\CascadiaMono.ttf",
        "C:\\Windows\\Fonts\\consola.ttf",
        "C:\\Windows\\Fonts\\segoeui.ttf"
    };
    for (const char* fontPath : fontCandidates) {
        FILE* f = nullptr;
        if (fopen_s(&f, fontPath, "rb") == 0 && f) {
            fclose(f);
            mainFont = io.Fonts->AddFontFromFileTTF(fontPath, 15.5f * dpiScale, &fontConfig);
            if (mainFont) break;
        }
    }
    if (!mainFont) {
        io.Fonts->AddFontDefault();
    }

    ApplyTerminalMinimalistTheme();
    if (dpiScale > 1.05f) {
        ImGui::GetStyle().ScaleAllSizes(dpiScale);
    }

    ImGui_ImplWin32_Init(hWnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    // Application state
    TableManager tableMgr;
    SocketDbClient socketClient;
    GraphRenderer graphRenderer;
    AsyncSortEngine sortEngine;
    GpuComputeGenerator gpuDataGen;
    gpuDataGen.Initialize(g_pd3dDevice, g_pd3dDeviceContext);
    GpuSearchEngine gpuSearchEngine;
    gpuSearchEngine.Initialize(g_pd3dDevice, g_pd3dDeviceContext);
    AsyncCsvLoader csvLoader;
    csvLoader.Initialize(g_pd3dDevice, g_pd3dDeviceContext);

    RightPaneView currentView = RightPaneView::TableView;

    float leftPaneWidth = 330.0f;
    char tableFilterBuf[128] = "";
    char rowSearchBuf[128] = "";
    float searchDebounceTimer = 0.0f;
    bool searchNeedsDispatch = false;
    bool liveSearchEnabled = true;
    std::string lastActiveTableIdForLiveSearch = "";
    std::string pendingSearchQuery = "";
    int jumpToRowIndex = 0;

    // 2D & 3D Graph column pickers
    int graph2DColX = -1; // -1: Row/Tick Index (#0, #1, ...)
    int graph2DColY = 0;  // First numeric column
    int graphColX = 1; // e.g. Price
    int graphColY = 6; // e.g. Volume
    int graphColZ = 7; // e.g. Trades/sec
    
    // Modal state
    bool showCustomGenModal = false;
    int genCols = 25;
    int genRows = 1500;
    char genNameBuf[128] = "TELEMETRY_MATRIX_V2";

    bool showGpuGenModal = false;
    int gpuGenCount = 10000000; // 10M default
    char gpuGenNameBuf[128] = "GPU_TELEMETRY_MATRIX_10M";
    double lastGpuGenTimeMs = 0.0;
    size_t lastGpuGenCount = 0;
    bool gpuEnableSplicing = true;
    int gpuSlicePreset = 2; // 0: 64K, 1: 256K, 2: 1M (Recommended for 1GB VRAM), 3: 2.5M, 4: 5M, 5: Custom
    int gpuCustomSliceCount = 1000000;
    bool gpuReplaceExisting = true;

    bool showSocketModal = false;
    char sockHostBuf[128] = "127.0.0.1";
    int sockPort = 9123;
    char sockPassBuf[128] = "admin123";

    std::string toastMessage = "";
    float toastTimer = 0.0f;
    bool vsync = true;
    bool showColumnVisibilityPopup = false;
    float currentScrollX = 0.0f;
    float currentScrollY = 0.0f;

    // Main loop
    bool done = false;
    while (!done) {
        MSG msg;
        while (PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
            if (msg.message == WM_QUIT)
                done = true;
        }
        if (done) break;

        float currentTime = (float)ImGui::GetTime();

        // Search Debounce & Dispatch Handler
        if (searchNeedsDispatch) {
            searchDebounceTimer -= io.DeltaTime;
            if (searchDebounceTimer <= 0.0f) {
                searchNeedsDispatch = false;
                auto active = tableMgr.GetActiveTable();
                if (active) {
                    active->searchFilter = pendingSearchQuery;
                    if (pendingSearchQuery.empty()) {
                        active->isFilteredOrSorted = false;
                        active->filteredRowIndices.clear();
                        active->filteredRowIndices.shrink_to_fit();
                        if (active->sortColumn >= 0) {
                            active->Sort(active->sortColumn, active->sortAscending);
                        }
                    } else if (active->isGpuBacked && active->gpuRecords.size() > 500000) {
                        gpuSearchEngine.StartAsyncSearch(active->gpuRecords, pendingSearchQuery, 2000000);
                    } else {
                        active->ApplyFilter();
                        if (active->sortColumn >= 0) {
                            active->Sort(active->sortColumn, active->sortAscending);
                        }
                    }
                }
            }
        }

        // Async Sort Completed Handler
        if (sortEngine.IsCompleted()) {
            std::vector<uint32_t> sortedIndices;
            if (sortEngine.TakeResult(sortedIndices)) {
                auto active = tableMgr.GetActiveTable();
                if (active) {
                    active->SetFilteredIndices(std::move(sortedIndices), sortEngine.GetColumnIndex(), sortEngine.GetAscending());
                    char toastBuf[256];
                    snprintf(toastBuf, sizeof(toastBuf), "SORTED %zu ROWS [%s] IN %.3fs (%.1fM ROWS/s)",
                             active->filteredRowIndices.size(),
                             sortEngine.GetColumnName().c_str(),
                             sortEngine.GetElapsedSeconds(),
                             sortEngine.GetRowsPerSecond() / 1e6);
                    toastMessage = toastBuf;
                    toastTimer = 4.5f;
                }
            }
        }
        if (sortEngine.WasCancelled()) {
            toastMessage = "SORT CANCELLED BY USER";
            toastTimer = 3.0f;
        }

        // Async CSV Ingest Completed Handler
        if (csvLoader.IsCompleted()) {
            auto loadedTable = csvLoader.TakeResult();
            if (loadedTable) {
                tableMgr.GetTables().push_back(loadedTable);
                tableMgr.SetActiveIndex((int)tableMgr.GetTables().size() - 1);
                rowSearchBuf[0] = '\0';
                
                char toastBuf[256];
                snprintf(toastBuf, sizeof(toastBuf), "LOADED %zu ROWS (%.1f MB) IN %.2fs (%.1f MB/s)!",
                         loadedTable->rows.size(),
                         (double)csvLoader.GetTotalBytes() / (1024.0 * 1024.0),
                         csvLoader.GetElapsedSeconds(),
                         csvLoader.GetThroughputMBs());
                toastMessage = toastBuf;
                toastTimer = 5.0f;
            } else if (!csvLoader.GetError().empty()) {
                toastMessage = "CSV ERROR: " + csvLoader.GetError();
                toastTimer = 4.5f;
            }
        }
        if (csvLoader.WasCancelled()) {
            toastMessage = "CSV IMPORT CANCELLED BY USER";
            toastTimer = 3.0f;
        }

        // Socket Stream Ingest
        if (socketClient.GetState() == SocketState::Connected) {
            if (socketClient.HasNewSnapshot()) {
                auto snapshot = socketClient.TakeSnapshot();
                auto liveTable = tableMgr.EnsureLiveTable();
                liveTable->SetLiveSnapshot(snapshot, currentTime);
                toastMessage = "INITIALIZED LIVE 1500-ROW DATASET";
                toastTimer = 3.5f;
            }

            auto deltas = socketClient.TakeDeltas();
            if (!deltas.empty()) {
                auto liveTable = tableMgr.EnsureLiveTable();
                for (const auto& delta : deltas) {
                    liveTable->ApplyDelta(delta.rowIndex, delta.cells, currentTime);
                }
            }
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->Pos);
        ImGui::SetNextWindowSize(viewport->Size);
        ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                     ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
                                     ImGuiWindowFlags_MenuBar;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
        ImGui::Begin("MainDockHost", nullptr, hostFlags);
        ImGui::PopStyleVar(3);

        // =========================================================================
        // Top Menu Bar
        // =========================================================================
        // Global Keyboard Shortcut: Ctrl+O to Load CSV
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) {
            std::string csvPath;
            if (OpenFileDialog(hWnd, csvPath)) {
                csvLoader.Start(csvPath);
            }
        }

        if (ImGui::BeginMenuBar()) {
            if (ImGui::BeginMenu("SOCKET_DB")) {
                if (socketClient.GetState() == SocketState::Connected) {
                    if (ImGui::MenuItem("DISCONNECT STREAM", "Ctrl+D")) {
                        socketClient.Disconnect();
                        toastMessage = "SOCKET DISCONNECTED";
                        toastTimer = 3.0f;
                    }
                } else {
                    if (ImGui::MenuItem("CONNECT TO SOCKET DB...", "Ctrl+K")) {
                        showSocketModal = true;
                    }
                    if (ImGui::MenuItem("SPAWN LOCAL DB SERVER", "Ctrl+S")) {
                        if (SpawnLocalDbServer(sockPort, sockPassBuf)) {
                            toastMessage = "SPAWNED DB_SERVER.EXE ON :" + std::to_string(sockPort);
                            toastTimer = 4.0f;
                        } else {
                            toastMessage = "FAILED TO SPAWN DB_SERVER.EXE";
                            toastTimer = 4.0f;
                        }
                    }
                }
                ImGui::Separator();
                if (ImGui::MenuItem("SOCKET CONNECTION SETTINGS...", nullptr)) {
                    showSocketModal = true;
                }
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("VISUALIZER")) {
                if (ImGui::MenuItem("Table 2D Scroller View", "Ctrl+1", currentView == RightPaneView::TableView)) {
                    currentView = RightPaneView::TableView;
                }
                if (ImGui::MenuItem("2D High-Res Chart (Dynamic LOD)", "Ctrl+2", currentView == RightPaneView::GraphView2D)) {
                    currentView = RightPaneView::GraphView2D;
                }
                if (ImGui::MenuItem("3D RGB Surface & Graph View", "Ctrl+3", currentView == RightPaneView::GraphView3D)) {
                    currentView = RightPaneView::GraphView3D;
                }
                ImGui::Separator();
                ImGui::MenuItem("3D Auto-Spin", nullptr, &graphRenderer.autoSpin);
                ImGui::MenuItem("Show 3D Coordinate Axes", nullptr, &graphRenderer.showAxes);
                ImGui::MenuItem("Show 3D Bounding Grid", nullptr, &graphRenderer.showGrid);
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("FILE")) {
                if (ImGui::MenuItem("OPEN / LOAD CSV...", "Ctrl+O")) {
                    std::string csvPath;
                    if (OpenFileDialog(hWnd, csvPath)) {
                        csvLoader.Start(csvPath);
                    }
                }
                if (ImGui::MenuItem("CREATE MATRIX...", "Ctrl+N")) {
                    showCustomGenModal = true;
                }
                if (ImGui::MenuItem("EXPORT DUMP (CSV)", "Ctrl+E")) {
                    auto active = tableMgr.GetActiveTable();
                    if (active) {
                        ExportToCSV(active, active->id + "_export.csv");
                        toastMessage = "EXPORTED TO " + active->id + "_export.csv";
                        toastTimer = 3.5f;
                    }
                }
                ImGui::Separator();
                if (ImGui::MenuItem("QUIT", "Alt+F4")) {
                    done = true;
                }
                ImGui::EndMenu();
            }

            if (ImGui::BeginMenu("VIEW")) {
                auto active = tableMgr.GetActiveTable();
                if (active) {
                    ImGui::MenuItem("PIN FIRST COLUMN", nullptr, &active->pinFirstColumn);
                    if (ImGui::MenuItem("COLUMN VISIBILITY MATRIX...")) {
                        showColumnVisibilityPopup = true;
                    }
                    if (ImGui::MenuItem("SELECT ALL ROWS", "Ctrl+A")) {
                        active->SelectAll();
                    }
                    if (ImGui::MenuItem("CLEAR SELECTION", "Escape")) {
                        active->ClearSelection();
                    }
                }
                ImGui::Separator();
                ImGui::MenuItem("VSYNC LOCK (60Hz)", nullptr, &vsync);
                ImGui::EndMenu();
            }

            // Quick View Switcher Buttons in Top Bar
            ImGui::SameLine();
            if (currentView != RightPaneView::GraphView2D) {
                if (ImGui::SmallButton("[ 📈 2D CHART ]")) {
                    currentView = RightPaneView::GraphView2D;
                }
                ImGui::SameLine();
            }
            if (currentView != RightPaneView::GraphView3D) {
                if (ImGui::SmallButton("[ 🌐 3D SURFACE ]")) {
                    currentView = RightPaneView::GraphView3D;
                }
                ImGui::SameLine();
            }
            if (currentView != RightPaneView::TableView) {
                if (ImGui::SmallButton("[ 📋 TABLE ]")) {
                    currentView = RightPaneView::TableView;
                }
                ImGui::SameLine();
            }

            // Quick Connect Button
            ImGui::SameLine();
            if (socketClient.GetState() == SocketState::Connected) {
                if (ImGui::SmallButton("[ DISCONNECT DB ]")) {
                    socketClient.Disconnect();
                }
            } else {
                if (ImGui::SmallButton("[ CONNECT SOCKET DB ]")) {
                    showSocketModal = true;
                }
            }

            // Network HUD
            float menuRightX = ImGui::GetWindowWidth() - 680.0f;
            if (menuRightX > ImGui::GetCursorPosX()) {
                ImGui::SetCursorPosX(menuRightX);
                
                if (socketClient.GetState() == SocketState::Connected) {
                    float pulse = 0.6f + 0.4f * sinf(currentTime * 6.0f);
                    ImGui::TextColored(ImVec4(0.0f, 1.0f * pulse, 0.45f * pulse, 1.0f), "● [LIVE :%d]", sockPort);
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(0.85f, 0.95f, 0.85f, 1.0f), "%.0f PKT/s | %.1f KB/s | %zu MUT",
                                       socketClient.GetPacketsPerSec(),
                                       socketClient.GetInboundKbps(),
                                       socketClient.GetTotalMutations());
                } else if (socketClient.GetState() == SocketState::Connecting || socketClient.GetState() == SocketState::Authenticating) {
                    ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.2f, 1.0f), "⚡ %s", socketClient.GetStateString().c_str());
                } else {
                    ImGui::TextDisabled("[SOCKET: OFF]");
                }

                size_t procRamMB = GetProcessWorkingSetMB();
                ImGui::SameLine();
                ImGui::TextDisabled("|");
                ImGui::SameLine();
                if (procRamMB > 4000) {
                    ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "RAM: %zu MB", procRamMB);
                } else {
                    ImGui::TextColored(ImVec4(0.20f, 0.95f, 0.45f, 1.0f), "RAM: %zu MB", procRamMB);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("[ 🧹 PURGE ]")) {
                    tableMgr.PurgeOldGpuTables();
                    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
                    toastMessage = "PURGED INACTIVE TABLES & FREED SYSTEM RAM";
                    toastTimer = 3.5f;
                }

                ImGui::SameLine();
                ImGui::TextDisabled("|");
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.85f, 0.95f, 0.85f, 1.0f), "FPS: %.1f", io.Framerate);
            }

            ImGui::EndMenuBar();
        }

        // Layout Dimensions
        float contentHeight = ImGui::GetContentRegionAvail().y - 26.0f;
        float totalWidth = ImGui::GetContentRegionAvail().x;

        if (leftPaneWidth < 220.0f) leftPaneWidth = 220.0f;
        if (leftPaneWidth > totalWidth - 350.0f) leftPaneWidth = totalWidth - 350.0f;

        // -------------------------------------------------------------------------
        // LEFT PANE: List of Tables
        // -------------------------------------------------------------------------
        ImGui::BeginChild("LeftPane", ImVec2(leftPaneWidth, contentHeight), true);
        
        ImGui::TextColored(ImVec4(0.0f, 0.95f, 0.45f, 1.0f), ">_ REPOSITORY");
        ImGui::SameLine(ImGui::GetWindowWidth() - 170.0f);
        if (ImGui::SmallButton("+SOCKET")) {
            showSocketModal = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("+NEW")) {
            showCustomGenModal = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("+CSV")) {
            std::string csvPath;
            if (OpenFileDialog(hWnd, csvPath)) {
                csvLoader.Start(csvPath);
            }
        }

        // Quick Load CSV Button
        if (ImGui::Button("[ 📂 LOAD FROM CSV (Ctrl+O) ]", ImVec2(-1, 24))) {
            std::string csvPath;
            if (OpenFileDialog(hWnd, csvPath)) {
                csvLoader.Start(csvPath);
            }
        }

        // Quick 1M Rows Stress Test Button
        if (ImGui::Button("[ CPU STRESS TEST (1M ROWS) ]", ImVec2(-1, 24))) {
            tableMgr.AddOneMillionStressTestTable();
            toastMessage = "ALLOCATED 1,000,000 RECORDS (16M CELLS)";
            toastTimer = 4.0f;
        }

        // Quick GPU Compute Generator (1M to 100M Scaling)
        if (ImGui::Button("[ GPU COMPUTE GENERATOR ]", ImVec2(-1, 26))) {
            showGpuGenModal = true;
        }

        ImGui::Separator();
        ImGui::Spacing();

        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##TableFilter", "> filter tables...", tableFilterBuf, sizeof(tableFilterBuf));
        ImGui::Spacing();

        std::string tableQuery = tableFilterBuf;
        std::transform(tableQuery.begin(), tableQuery.end(), tableQuery.begin(), [](unsigned char c){ return (char)tolower(c); });

        auto& tables = tableMgr.GetTables();
        for (int i = 0; i < (int)tables.size(); ++i) {
            auto& t = tables[i];
            
            std::string tNameLower = t->name;
            std::transform(tNameLower.begin(), tNameLower.end(), tNameLower.begin(), [](unsigned char c){ return (char)tolower(c); });
            std::string tCatLower = t->category;
            std::transform(tCatLower.begin(), tCatLower.end(), tCatLower.begin(), [](unsigned char c){ return (char)tolower(c); });

            if (!tableQuery.empty() && tNameLower.find(tableQuery) == std::string::npos && tCatLower.find(tableQuery) == std::string::npos) {
                continue;
            }

            bool isSelected = (tableMgr.GetActiveIndex() == i);
            ImGui::PushID(i);

            float availWidth = ImGui::GetContentRegionAvail().x;
            float closeBtnWidth = 24.0f;
            float cardWidth = availWidth - closeBtnWidth - 4.0f;

            if (isSelected) {
                ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.08f, 0.18f, 0.10f, 0.95f));
            } else {
                ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.03f, 0.05f, 0.03f, 0.60f));
            }

            std::string label = "  " + t->name;
            if (ImGui::Selectable(label.c_str(), isSelected, 0, ImVec2(cardWidth, 42.0f))) {
                tableMgr.SetActiveIndex(i);
                if (t) {
                    strncpy_s(rowSearchBuf, t->searchFilter.c_str(), sizeof(rowSearchBuf));
                }
            }
            ImGui::PopStyleColor();

            ImVec2 cardMin = ImGui::GetItemRectMin();
            ImVec2 cardMax = ImGui::GetItemRectMax();
            ImDrawList* dl = ImGui::GetWindowDrawList();

            if (t->isLiveStreaming) {
                float glow = 0.5f + 0.5f * sinf(currentTime * 8.0f);
                dl->AddRectFilled(cardMin, ImVec2(cardMin.x + 3.0f, cardMax.y), ImGui::GetColorU32(ImVec4(0.00f, 1.0f * glow, 0.5f * glow, 1.0f)));
            } else if (isSelected) {
                dl->AddRectFilled(cardMin, ImVec2(cardMin.x + 3.0f, cardMax.y), ImGui::GetColorU32(ImVec4(0.00f, 0.95f, 0.45f, 1.0f)));
            }
            dl->AddRect(cardMin, cardMax, ImGui::GetColorU32(ImVec4(0.12f, 0.18f, 0.13f, isSelected ? 0.9f : 0.4f)), 0.0f);

            size_t rCount = t->isGpuBacked ? t->gpuRecords.size() : t->rows.size();
            std::string metaStr = "[" + t->category + "] " + std::to_string(t->columns.size()) + "C x " + std::to_string(rCount) + "R";
            dl->AddText(ImVec2(cardMin.x + 14.0f, cardMin.y + 23.0f), ImGui::GetColorU32(ImVec4(0.50f, 0.65f, 0.52f, 1.0f)), metaStr.c_str());

            // Close / unload button on right side of card
            ImGui::SameLine(0, 4.0f);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.04f, 0.04f, 0.6f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.15f, 0.15f, 0.95f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.90f, 0.45f, 0.45f, 1.0f));
            if (ImGui::Button("x", ImVec2(closeBtnWidth, 42.0f))) {
                tableMgr.RemoveTable(i);
                SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
                toastMessage = "UNLOADED TABLE & FREED RAM";
                toastTimer = 2.5f;
                ImGui::PopStyleColor(3);
                ImGui::PopID();
                break;
            }
            ImGui::PopStyleColor(3);

            ImGui::Spacing();
            ImGui::PopID();
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::TextColored(ImVec4(0.0f, 0.95f, 0.45f, 1.0f), ">_ TELEMETRY");
        size_t totalCells = 0;
        size_t totalRows = 0;
        size_t estRamMB = 0;
        for (const auto& tb : tables) {
            size_t rCount = tb->isGpuBacked ? tb->gpuRecords.size() : tb->rows.size();
            totalRows += rCount;
            totalCells += rCount * tb->columns.size();
            if (tb->isGpuBacked) {
                estRamMB += (tb->gpuRecords.size() * sizeof(GpuTelemetryRecord)) / (1024 * 1024);
            } else {
                estRamMB += (rCount * tb->columns.size() * 28) / (1024 * 1024);
            }
        }
        ImGui::Text("TABLES  : %zu", tables.size());
        ImGui::Text("RECORDS : %zu", totalRows);
        ImGui::Text("CELLS   : %zu", totalCells);
        ImGui::Text("EST. RAM: ~%zu MB", estRamMB);
        ImGui::Text("SOCKET  : %s", socketClient.GetStateString().c_str());

        ImGui::EndChild();

        // -------------------------------------------------------------------------
        // Splitter
        // -------------------------------------------------------------------------
        ImGui::SameLine();
        ImGui::InvisibleButton("vsplitter", ImVec2(5.0f, contentHeight));
        if (ImGui::IsItemActive()) {
            leftPaneWidth += io.MouseDelta.x;
        }
        if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32(ImVec4(0.00f, 0.95f, 0.45f, 0.8f)));
        } else {
            ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32(ImVec4(0.12f, 0.16f, 0.13f, 0.8f)));
        }
        ImGui::SameLine();

        // -------------------------------------------------------------------------
        // RIGHT PANE: Dual Mode (Table 2D Scroller OR 3D RGB Graph Visualizer)
        // -------------------------------------------------------------------------
        float rightPaneWidth = ImGui::GetContentRegionAvail().x;
        ImGui::BeginChild("RightPane", ImVec2(rightPaneWidth, contentHeight), true);

        auto activeTable = tableMgr.GetActiveTable();
        if (activeTable) {
            // Header Bar
            ImGui::BeginGroup();
            ImGui::TextColored(ImVec4(0.00f, 0.95f, 0.45f, 1.0f), "> %s", activeTable->name.c_str());
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.18f, 0.82f, 1.00f, 1.0f), "[%s]", activeTable->category.c_str());
            if (activeTable->isLiveStreaming) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.00f, 1.00f, 0.50f, 1.0f), "⚡ [STREAMING %zu ROWS]", activeTable->rows.size());
            }
            ImGui::TextDisabled("// %s", activeTable->description.c_str());
            ImGui::EndGroup();

            ImGui::SameLine(ImGui::GetWindowWidth() - 670.0f);
            ImGui::BeginGroup();
            
            // View Mode Toggle Buttons
            if (currentView == RightPaneView::TableView) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.35f, 0.20f, 1.0f));
                ImGui::Button("[ 📋 TABLE ]");
                ImGui::PopStyleColor();
            } else {
                if (ImGui::Button("[ 📋 TABLE ]")) {
                    currentView = RightPaneView::TableView;
                }
            }
            ImGui::SameLine();
            if (currentView == RightPaneView::GraphView2D) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.35f, 0.20f, 1.0f));
                ImGui::Button("[ 📈 2D CHART (LOD) ]");
                ImGui::PopStyleColor();
            } else {
                if (ImGui::Button("[ 📈 2D CHART (LOD) ]")) {
                    currentView = RightPaneView::GraphView2D;
                }
            }
            ImGui::SameLine();
            if (currentView == RightPaneView::GraphView3D) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.35f, 0.20f, 1.0f));
                ImGui::Button("[ 🌐 3D SURFACE ]");
                ImGui::PopStyleColor();
            } else {
                if (ImGui::Button("[ 🌐 3D SURFACE ]")) {
                    currentView = RightPaneView::GraphView3D;
                }
            }

            ImGui::SameLine();
            if (ImGui::Button("[ 📂 LOAD CSV ]")) {
                std::string csvPath;
                if (OpenFileDialog(hWnd, csvPath)) {
                    csvLoader.Start(csvPath);
                }
            }

            ImGui::SameLine();
            if (ImGui::Button("[ DUMP CSV ]")) {
                ExportToCSV(activeTable, activeTable->id + "_export.csv");
                toastMessage = "EXPORTED: " + activeTable->id + "_export.csv";
                toastTimer = 3.5f;
            }
            ImGui::SameLine();
            if (ImGui::Button("[ COLS ]")) {
                showColumnVisibilityPopup = true;
            }
            ImGui::EndGroup();

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            // -----------------------------------------------------------------
            // MODE 1: 2D HIGH-RES TIME-SERIES / SCATTER CHART (DYNAMIC LOD)
            // -----------------------------------------------------------------
            if (currentView == RightPaneView::GraphView2D) {
                auto numCols = activeTable->GetNumericColumnIndices();
                if (!numCols.empty()) {
                    if (std::find(numCols.begin(), numCols.end(), graph2DColY) == numCols.end()) graph2DColY = numCols[0];
                }

                // 2D Toolbar
                ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "X-AXIS:");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(160.0f);
                std::string comboLabel2DX = (graph2DColX < 0) ? "[ROW / TICK INDEX]" :
                    ((graph2DColX < (int)activeTable->columns.size()) ? activeTable->columns[graph2DColX].name : "Select X");
                
                if (ImGui::BeginCombo("##Combo2DX", comboLabel2DX.c_str())) {
                    if (ImGui::Selectable("[ROW / TICK INDEX]", graph2DColX == -1)) graph2DColX = -1;
                    for (size_t c = 0; c < activeTable->columns.size(); ++c) {
                        bool sel = (graph2DColX == (int)c);
                        if (ImGui::Selectable(activeTable->columns[c].name.c_str(), sel)) graph2DColX = (int)c;
                        if (sel) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }

                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.0f, 0.95f, 0.45f, 1.0f), "Y-SERIES:");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(160.0f);
                std::string comboLabel2DY = (graph2DColY >= 0 && graph2DColY < (int)activeTable->columns.size()) ? activeTable->columns[graph2DColY].name : "Select Y";
                if (ImGui::BeginCombo("##Combo2DY", comboLabel2DY.c_str())) {
                    for (int c : numCols) {
                        bool sel = (graph2DColY == c);
                        if (ImGui::Selectable(activeTable->columns[c].name.c_str(), sel)) graph2DColY = c;
                        if (sel) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }

                ImGui::SameLine();
                if (ImGui::Button("[ ↺ RESET VIEW / 100% ]")) {
                    graphRenderer.Reset2DView();
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("100K")) { graphRenderer.zoomLevelX = 26.0f; graphRenderer.panOffsetX = 0.0f; }
                ImGui::SameLine();
                if (ImGui::SmallButton("10K"))  { graphRenderer.zoomLevelX = 260.0f; graphRenderer.panOffsetX = 0.0f; }
                ImGui::SameLine();
                if (ImGui::SmallButton("1K"))   { graphRenderer.zoomLevelX = 2600.0f; graphRenderer.panOffsetX = 0.0f; }
                ImGui::SameLine();
                if (ImGui::SmallButton("100"))  { graphRenderer.zoomLevelX = 10000.0f; graphRenderer.panOffsetX = 0.0f; }

                ImGui::SameLine();
                ImGui::Checkbox("NEON FILL", &graphRenderer.showAreaFill);
                ImGui::SameLine();
                ImGui::Checkbox("CROSSHAIR", &graphRenderer.showCrosshair);
                ImGui::SameLine();
                ImGui::Checkbox("MINIMAP", &graphRenderer.showMinimap);
                ImGui::SameLine();
                ImGui::TextDisabled("(Scroll to Zoom | Drag to Pan)");

                ImGui::Spacing();

                // Cached 2D points from active table
                static std::vector<DataPoint2D> cached2DPoints;
                static float cachedMinX2D = 0, cachedMaxX2D = 1;
                static float cachedMinY2D = 0, cachedMaxY2D = 1;
                static std::string lastCachedTableId2D = "";
                static int lastCachedColX2D = -999, lastCachedColY2D = -999;
                static size_t lastCachedRowCount2D = 0;
                static std::string lastCachedSearchFilter2D = "";
                static int lastCachedSortCol2D = -1;
                static bool lastCachedSortAsc2D = true;

                bool needs2DPointExtraction = (activeTable->id != lastCachedTableId2D) ||
                                              (graph2DColX != lastCachedColX2D) ||
                                              (graph2DColY != lastCachedColY2D) ||
                                              (activeTable->GetRowCount() != lastCachedRowCount2D) ||
                                              (activeTable->searchFilter != lastCachedSearchFilter2D) ||
                                              (activeTable->sortColumn != lastCachedSortCol2D) ||
                                              (activeTable->sortAscending != lastCachedSortAsc2D) ||
                                              (activeTable->isLiveStreaming);

                if (needs2DPointExtraction) {
                    lastCachedTableId2D = activeTable->id;
                    lastCachedColX2D = graph2DColX;
                    lastCachedColY2D = graph2DColY;
                    lastCachedRowCount2D = activeTable->GetRowCount();
                    lastCachedSearchFilter2D = activeTable->searchFilter;
                    lastCachedSortCol2D = activeTable->sortColumn;
                    lastCachedSortAsc2D = activeTable->sortAscending;

                    activeTable->Extract2DPoints(graph2DColX, graph2DColY, cached2DPoints, cachedMinX2D, cachedMaxX2D, cachedMinY2D, cachedMaxY2D);
                }

                std::string name2DX = (graph2DColX < 0) ? "TICK_INDEX" :
                    ((graph2DColX < (int)activeTable->columns.size()) ? activeTable->columns[graph2DColX].name : "X");
                std::string name2DY = (graph2DColY >= 0 && graph2DColY < (int)activeTable->columns.size()) ? activeTable->columns[graph2DColY].name : "Y";

                ImVec2 canvasPos = ImGui::GetCursorScreenPos();
                ImVec2 canvasSize = ImGui::GetContentRegionAvail();
                canvasSize.y -= 4.0f;
                if (canvasSize.y < 200.0f) canvasSize.y = 200.0f;

                ImGui::InvisibleButton("2DGraphCanvas", canvasSize);
                graphRenderer.Render2DHighRes(ImGui::GetWindowDrawList(), canvasPos, canvasSize, cached2DPoints, name2DX, name2DY, cachedMinX2D, cachedMaxX2D, cachedMinY2D, cachedMaxY2D, io.DeltaTime);
            }
            // -----------------------------------------------------------------
            // MODE 2: 3D RGB SURFACE & GRAPH VISUALIZER VIEW
            // -----------------------------------------------------------------
            else if (currentView == RightPaneView::GraphView3D) {
                // Ensure valid column indices for active table
                auto numCols = activeTable->GetNumericColumnIndices();
                if (!numCols.empty()) {
                    if (std::find(numCols.begin(), numCols.end(), graphColX) == numCols.end()) graphColX = numCols[0];
                    if (std::find(numCols.begin(), numCols.end(), graphColY) == numCols.end()) graphColY = numCols[numCols.size() > 1 ? 1 : 0];
                    if (std::find(numCols.begin(), numCols.end(), graphColZ) == numCols.end()) graphColZ = numCols[numCols.size() > 2 ? 2 : 0];
                }

                // Toolbar: 3-Column Pickers
                ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "X-AXIS:");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(140.0f);
                std::string comboLabelX = (graphColX >= 0 && graphColX < (int)activeTable->columns.size()) ? activeTable->columns[graphColX].name : "Select X";
                if (ImGui::BeginCombo("##ComboX", comboLabelX.c_str())) {
                    for (int c : numCols) {
                        bool sel = (graphColX == c);
                        if (ImGui::Selectable(activeTable->columns[c].name.c_str(), sel)) graphColX = c;
                        if (sel) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }

                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.3f, 0.7f, 1.0f, 1.0f), "Y/DEPTH:");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(140.0f);
                std::string comboLabelY = (graphColY >= 0 && graphColY < (int)activeTable->columns.size()) ? activeTable->columns[graphColY].name : "Select Y";
                if (ImGui::BeginCombo("##ComboY", comboLabelY.c_str())) {
                    for (int c : numCols) {
                        bool sel = (graphColY == c);
                        if (ImGui::Selectable(activeTable->columns[c].name.c_str(), sel)) graphColY = c;
                        if (sel) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }

                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.5f, 1.0f), "Z/ALTITUDE:");
                ImGui::SameLine();
                ImGui::SetNextItemWidth(140.0f);
                std::string comboLabelZ = (graphColZ >= 0 && graphColZ < (int)activeTable->columns.size()) ? activeTable->columns[graphColZ].name : "Select Z";
                if (ImGui::BeginCombo("##ComboZ", comboLabelZ.c_str())) {
                    for (int c : numCols) {
                        bool sel = (graphColZ == c);
                        if (ImGui::Selectable(activeTable->columns[c].name.c_str(), sel)) graphColZ = c;
                        if (sel) ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }

                ImGui::SameLine();
                ImGui::TextDisabled("|");
                ImGui::SameLine();

                // Graph Mode Selector
                const char* modeNames[] = { "3D RGB SURFACE", "3D POINT CLOUD", "3D WIREFRAME", "2D CORRELATION" };
                int currentModeIdx = (int)graphRenderer.mode;
                ImGui::SetNextItemWidth(160.0f);
                if (ImGui::Combo("##GraphMode", &currentModeIdx, modeNames, 4)) {
                    graphRenderer.mode = (GraphMode)currentModeIdx;
                }

                ImGui::SameLine();
                // Color Palette Selector
                const char* paletteNames[] = { "Turbo RGB", "Jet Spectrum", "Plasma", "Matrix Neon", "Fire Amber" };
                int currentPalIdx = (int)graphRenderer.palette;
                ImGui::SetNextItemWidth(130.0f);
                if (ImGui::Combo("##Palette", &currentPalIdx, paletteNames, 5)) {
                    graphRenderer.palette = (ColorPalette)currentPalIdx;
                }

                ImGui::Spacing();

                // Secondary controls bar: Auto-Spin, Grid, Scale Numbers, Axes, Mode-Specific Toggles, Reset Camera
                ImGui::Checkbox("AUTO-SPIN", &graphRenderer.autoSpin);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(80.0f);
                ImGui::SliderFloat("SPEED", &graphRenderer.spinSpeed, 0.1f, 2.0f, "%.1fx");
                ImGui::SameLine();
                ImGui::Checkbox("AXES", &graphRenderer.showAxes);
                ImGui::SameLine();
                ImGui::Checkbox("GRID", &graphRenderer.showGrid);
                ImGui::SameLine();
                ImGui::Checkbox("SCALE NUMS", &graphRenderer.showScaleNumbers);
                if (graphRenderer.showScaleNumbers) {
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(65.0f);
                    ImGui::SliderInt("STEPS", &graphRenderer.gridStepCount, 2, 8);
                }
                if (graphRenderer.mode == GraphMode::Surface3D) {
                    ImGui::SameLine();
                    ImGui::Checkbox("PTS OVERLAY", &graphRenderer.showPointsOnSurface);
                } else if (graphRenderer.mode == GraphMode::PointCloud3D) {
                    ImGui::SameLine();
                    ImGui::Checkbox("DROP-LINES", &graphRenderer.showDropLines);
                }
                ImGui::SameLine();
                if (ImGui::Button("RESET CAMERA")) {
                    graphRenderer.yaw = 45.0f;
                    graphRenderer.pitch = 28.0f;
                    graphRenderer.distance = 3.2f;
                }
                ImGui::SameLine();
                ImGui::TextDisabled("(Drag to Orbit | Scroll Wheel to Zoom)");

                ImGui::Spacing();

                // Cached 3D points from active table (Zero per-frame extraction / string parsing during orbit)
                static std::vector<DataPoint3D> cached3DPoints;
                static float cachedMinX = 0, cachedMaxX = 1;
                static float cachedMinY = 0, cachedMaxY = 1;
                static float cachedMinZ = 0, cachedMaxZ = 1;
                static std::string lastCachedTableId = "";
                static int lastCachedColX = -1, lastCachedColY = -1, lastCachedColZ = -1;
                static size_t lastCachedRowCount = 0;
                static std::string lastCachedSearchFilter = "";
                static int lastCachedSortCol = -1;
                static bool lastCachedSortAsc = true;

                bool needs3DPointExtraction = (activeTable->id != lastCachedTableId) ||
                                              (graphColX != lastCachedColX) ||
                                              (graphColY != lastCachedColY) ||
                                              (graphColZ != lastCachedColZ) ||
                                              (activeTable->GetRowCount() != lastCachedRowCount) ||
                                              (activeTable->searchFilter != lastCachedSearchFilter) ||
                                              (activeTable->sortColumn != lastCachedSortCol) ||
                                              (activeTable->sortAscending != lastCachedSortAsc) ||
                                              (activeTable->isLiveStreaming);

                if (needs3DPointExtraction) {
                    lastCachedTableId = activeTable->id;
                    lastCachedColX = graphColX;
                    lastCachedColY = graphColY;
                    lastCachedColZ = graphColZ;
                    lastCachedRowCount = activeTable->GetRowCount();
                    lastCachedSearchFilter = activeTable->searchFilter;
                    lastCachedSortCol = activeTable->sortColumn;
                    lastCachedSortAsc = activeTable->sortAscending;

                    activeTable->Extract3DPoints(graphColX, graphColY, graphColZ, cached3DPoints, cachedMinX, cachedMaxX, cachedMinY, cachedMaxY, cachedMinZ, cachedMaxZ);
                }

                std::string nameX = (graphColX >= 0 && graphColX < (int)activeTable->columns.size()) ? activeTable->columns[graphColX].name : "X";
                std::string nameY = (graphColY >= 0 && graphColY < (int)activeTable->columns.size()) ? activeTable->columns[graphColY].name : "Y";
                std::string nameZ = (graphColZ >= 0 && graphColZ < (int)activeTable->columns.size()) ? activeTable->columns[graphColZ].name : "Z";

                // Canvas Viewport Area
                ImVec2 canvasPos = ImGui::GetCursorScreenPos();
                ImVec2 canvasSize = ImGui::GetContentRegionAvail();
                canvasSize.y -= 4.0f;
                if (canvasSize.y < 200.0f) canvasSize.y = 200.0f;

                ImGui::InvisibleButton("3DGraphCanvas", canvasSize);
                graphRenderer.Render(canvasPos, canvasSize, cached3DPoints, nameX, nameY, nameZ, cachedMinX, cachedMaxX, cachedMinY, cachedMaxY, cachedMinZ, cachedMaxZ, io.DeltaTime);
            }
            // -----------------------------------------------------------------
            // MODE 2: TABLE 2D SCROLLER VIEW
            // -----------------------------------------------------------------
            else {
                // Auto-configure live search on table change (>1M rows defaults to Enter/[SEARCH] button mode)
                if (activeTable && activeTable->id != lastActiveTableIdForLiveSearch) {
                    lastActiveTableIdForLiveSearch = activeTable->id;
                    size_t totalRows = activeTable->isGpuBacked ? activeTable->gpuRecords.size() : activeTable->rows.size();
                    if (totalRows > 1000000) {
                        liveSearchEnabled = false;
                    } else {
                        liveSearchEnabled = true;
                    }
                }

                ImGui::SetNextItemWidth(200.0f);
                bool enterPressed = ImGui::InputTextWithHint("##RowSearch", "> search records...", rowSearchBuf, sizeof(rowSearchBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                
                if (ImGui::IsItemEdited()) {
                    if (liveSearchEnabled) {
                        searchNeedsDispatch = true;
                        searchDebounceTimer = 0.15f; // 150ms debounce
                        pendingSearchQuery = rowSearchBuf;
                    } else if (strlen(rowSearchBuf) == 0) {
                        // If user cleared the input box, reset filter immediately
                        searchNeedsDispatch = true;
                        searchDebounceTimer = 0.0f;
                        pendingSearchQuery = "";
                    }
                }

                if (enterPressed) {
                    searchNeedsDispatch = true;
                    searchDebounceTimer = 0.0f; // Instant dispatch on Enter
                    pendingSearchQuery = rowSearchBuf;
                }

                ImGui::SameLine();
                if (ImGui::Button("[ SEARCH ]")) {
                    searchNeedsDispatch = true;
                    searchDebounceTimer = 0.0f;
                    pendingSearchQuery = rowSearchBuf;
                }

                if (strlen(rowSearchBuf) > 0) {
                    ImGui::SameLine();
                    if (ImGui::Button("CLEAR")) {
                        rowSearchBuf[0] = '\0';
                        searchNeedsDispatch = true;
                        searchDebounceTimer = 0.0f;
                        pendingSearchQuery = "";
                    }
                }

                ImGui::SameLine();
                ImGui::Checkbox("LIVE SEARCH", &liveSearchEnabled);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Live Search: Automatically filters while typing.\nWhen disabled (auto-configured for >1M rows), press ENTER or click [SEARCH].");
                }

                ImGui::SameLine();
                ImGui::TextDisabled("|");

                ImGui::SameLine();
                ImGui::Checkbox("PIN_COL0", &activeTable->pinFirstColumn);

                ImGui::SameLine();
                ImGui::TextDisabled("|");

                ImGui::SameLine();
                ImGui::SetNextItemWidth(70.0f);
                ImGui::InputInt("##JumpRow", &jumpToRowIndex, 1, 50);
                ImGui::SameLine();
                if (ImGui::Button("GOTO")) {
                    if (jumpToRowIndex < 0) jumpToRowIndex = 0;
                    if (jumpToRowIndex >= (int)activeTable->GetRowCount())
                        jumpToRowIndex = (int)activeTable->GetRowCount() - 1;
                    
                    float rowHeight = ImGui::GetTextLineHeightWithSpacing() + 6.0f;
                    ImGui::SetNextWindowScroll(ImVec2(-1.0f, jumpToRowIndex * rowHeight));
                }

                ImGui::SameLine();
                size_t totalRecords = activeTable->isGpuBacked ? activeTable->gpuRecords.size() : activeTable->rows.size();
                ImGui::TextColored(ImVec4(0.50f, 0.65f, 0.52f, 1.0f), "[MATCH: %zu / %zu]", activeTable->GetRowCount(), totalRecords);

                ImGui::Spacing();

                // 2D Scrollable Table
                ImGuiTableFlags tableFlags = ImGuiTableFlags_ScrollX |
                                             ImGuiTableFlags_ScrollY |
                                             ImGuiTableFlags_RowBg |
                                             ImGuiTableFlags_BordersOuter |
                                             ImGuiTableFlags_BordersV |
                                             ImGuiTableFlags_BordersH |
                                             ImGuiTableFlags_Resizable |
                                             ImGuiTableFlags_Reorderable |
                                             ImGuiTableFlags_Sortable |
                                             ImGuiTableFlags_Hideable |
                                             ImGuiTableFlags_SizingFixedFit;

                float tableHeight = ImGui::GetContentRegionAvail().y - 4.0f;

                if (ImGui::BeginTable("PreviewDataTable", (int)activeTable->columns.size(), tableFlags, ImVec2(0.0f, tableHeight))) {
                    int freezeCols = activeTable->pinFirstColumn ? 1 : 0;
                    ImGui::TableSetupScrollFreeze(freezeCols, 1);

                    for (int c = 0; c < (int)activeTable->columns.size(); ++c) {
                        const auto& col = activeTable->columns[c];
                        ImGuiTableColumnFlags colFlags = ImGuiTableColumnFlags_WidthFixed;
                        if (c == 0 && activeTable->pinFirstColumn) {
                            colFlags |= ImGuiTableColumnFlags_NoHide;
                        }
                        if (!col.visible) {
                            colFlags |= ImGuiTableColumnFlags_DefaultHide;
                        }
                        ImGui::TableSetupColumn(col.name.c_str(), colFlags, col.defaultWidth);
                    }

                    ImGui::TableHeadersRow();

                    static std::string s_lastRenderedTableId = "";
                    bool isNewTableInstance = (s_lastRenderedTableId != activeTable->id);
                    s_lastRenderedTableId = activeTable->id;

                    if (ImGuiTableSortSpecs* sortsSpecs = ImGui::TableGetSortSpecs()) {
                        if (isNewTableInstance) {
                            sortsSpecs->SpecsDirty = false; // Never auto-sort on table load/switch/generation
                        } else if (sortsSpecs->SpecsDirty && sortsSpecs->SpecsCount > 0) {
                            const ImGuiTableColumnSortSpecs* spec = &sortsSpecs->Specs[0];
                            bool asc = (spec->SortDirection == ImGuiSortDirection_Ascending);

                            if (activeTable->sortColumn != spec->ColumnIndex || activeTable->sortAscending != asc) {
                                if (activeTable->GetRowCount() > 50000) {
                                    if (!sortEngine.IsRunning()) {
                                        sortEngine.StartSort(activeTable, spec->ColumnIndex, asc);
                                    }
                                } else {
                                    activeTable->Sort(spec->ColumnIndex, asc);
                                }
                            }
                            sortsSpecs->SpecsDirty = false;
                        }
                    }

                    currentScrollX = ImGui::GetScrollX();
                    currentScrollY = ImGui::GetScrollY();

                    const float rowHeight = ImGui::GetTextLineHeightWithSpacing() + 6.0f;
                    ImGuiListClipper clipper;
                    clipper.Begin((int)activeTable->GetRowCount(), rowHeight);

                    char cellBuf[64];
                    while (clipper.Step()) {
                        for (int row_i = clipper.DisplayStart; row_i < clipper.DisplayEnd; ++row_i) {
                            size_t rowIdx = activeTable->GetRowIndex(row_i);
                            
                            bool isSelected = false;
                            float mutationTime = 0.0f;
                            if (!activeTable->isGpuBacked) {
                                if (rowIdx < activeTable->rows.size()) {
                                    isSelected = activeTable->rows[rowIdx].isSelected;
                                    mutationTime = activeTable->rows[rowIdx].lastMutationTime;
                                }
                            }

                            ImGui::TableNextRow(ImGuiTableRowFlags_None, rowHeight);

                            float timeSinceMutation = currentTime - mutationTime;
                            bool isFlashing = (timeSinceMutation >= 0.0f && timeSinceMutation < 0.35f);
                            float flashFactor = isFlashing ? (1.0f - (timeSinceMutation / 0.35f)) : 0.0f;

                            for (int col_i = 0; col_i < (int)activeTable->columns.size(); ++col_i) {
                                if (!ImGui::TableSetColumnIndex(col_i)) continue;

                                activeTable->GetCellText(rowIdx, col_i, cellBuf, sizeof(cellBuf));
                                const auto& colDef = activeTable->columns[col_i];

                                if (col_i == 0) {
                                    ImGui::PushID((int)rowIdx);
                                    if (ImGui::Selectable(cellBuf, isSelected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
                                        if (!io.KeyCtrl) activeTable->ClearSelection();
                                        if (!activeTable->isGpuBacked && rowIdx < activeTable->rows.size()) {
                                            activeTable->rows[rowIdx].isSelected = !activeTable->rows[rowIdx].isSelected;
                                        }
                                    }
                                    ImGui::PopID();
                                } else if (colDef.type == ColumnType::Status) {
                                    RenderStatusBadge(cellBuf);
                                } else if (colDef.type == ColumnType::Currency) {
                                    if (isFlashing) {
                                        ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.4f, 1.0f), "%s", cellBuf);
                                    } else {
                                        ImGui::TextColored(ImVec4(1.00f, 0.75f, 0.20f, 1.0f), "%s", cellBuf);
                                    }
                                } else if (colDef.type == ColumnType::Percentage) {
                                    if (cellBuf[0] == '+') {
                                        ImGui::TextColored(ImVec4(0.20f, 0.95f, 0.45f, 1.0f), "%s", cellBuf);
                                    } else if (cellBuf[0] == '-') {
                                        ImGui::TextColored(ImVec4(1.00f, 0.35f, 0.35f, 1.0f), "%s", cellBuf);
                                    } else {
                                        ImGui::TextColored(ImVec4(0.18f, 0.82f, 1.00f, 1.0f), "%s", cellBuf);
                                    }
                                } else if (colDef.type == ColumnType::Number) {
                                    if (isFlashing) {
                                        ImGui::TextColored(ImVec4(0.5f, 1.0f, 0.8f, 1.0f), "%s", cellBuf);
                                    } else {
                                        ImGui::TextColored(ImVec4(0.35f, 0.90f, 0.55f, 1.0f), "%s", cellBuf);
                                    }
                                } else {
                                    ImGui::TextUnformatted(cellBuf);
                                }

                                if (isFlashing && col_i > 0) {
                                    ImVec2 cellMin = ImGui::GetItemRectMin();
                                    ImVec2 cellMax = ImGui::GetItemRectMax();
                                    ImGui::GetWindowDrawList()->AddRectFilled(
                                        cellMin, cellMax,
                                        ImGui::GetColorU32(ImVec4(0.0f, 1.0f, 0.5f, 0.18f * flashFactor))
                                    );
                                }
                            }
                        }
                    }

                    ImGui::EndTable();
                }
            }
        } else {
            ImGui::TextDisabled("> NO DATA TABLE LOADED. CONNECT TO SOCKET DB OR SELECT A TABLE.");
        }

        ImGui::EndChild();

        // =========================================================================
        // Bottom Status Bar
        // =========================================================================
        ImGui::Spacing();
        ImGui::Separator();
        
        if (socketClient.GetState() == SocketState::Connected) {
            ImGui::TextColored(ImVec4(0.00f, 1.00f, 0.50f, 1.0f), "[STREAM_ONLINE]");
        } else {
            ImGui::TextColored(ImVec4(0.00f, 0.95f, 0.45f, 1.0f), "[SYS_READY]");
        }

        ImGui::SameLine();
        if (activeTable) {
            ImGui::Text("ACTIVE: \"%s\" | VIEW: %s | SCROLL: (X:%.0f, Y:%.0f) | PIN: %s | DIMS: %zuR x %zuC",
                        activeTable->name.c_str(),
                        (currentView == RightPaneView::GraphView2D) ? "2D_CHART_LOD" : ((currentView == RightPaneView::GraphView3D) ? "3D_SURFACE" : "TABLE_SCROLLER"),
                        currentScrollX,
                        currentScrollY,
                        activeTable->pinFirstColumn ? "LOCKED" : "UNLOCKED",
                        activeTable->GetRowCount(),
                        activeTable->columns.size());
        } else {
            ImGui::Text("IDLE");
        }

        ImGui::SameLine(ImGui::GetWindowWidth() - 430.0f);
        ImGui::TextDisabled("GPU: %s | VSYNC: %s", g_gpuAdapterName.c_str(), vsync ? "LOCKED_60HZ" : "UNLOCKED");

        // =========================================================================
        // Toast Notification Overlay
        // =========================================================================
        if (toastTimer > 0.0f) {
            toastTimer -= io.DeltaTime;
            ImGui::SetNextWindowPos(ImVec2(viewport->Size.x - 360.0f, viewport->Size.y - 65.0f));
            ImGui::SetNextWindowSize(ImVec2(340.0f, 40.0f));
            ImGui::Begin("ToastNotification", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
            ImGui::TextColored(ImVec4(0.0f, 1.0f, 0.5f, 1.0f), "[ACK]");
            ImGui::SameLine();
            ImGui::Text("%s", toastMessage.c_str());
            ImGui::End();
        }

        // =========================================================================
        // Socket DB Connection Modal
        // =========================================================================
        if (showSocketModal) {
            ImGui::OpenPopup("CONNECT TO REAL-TIME DATABASE ENGINE");
        }

        if (ImGui::BeginPopupModal("CONNECT TO REAL-TIME DATABASE ENGINE", &showSocketModal, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextColored(ImVec4(0.0f, 0.95f, 0.45f, 1.0f), "> CONFIGURE TCP SOCKET CONNECTION (PASSWORD AUTH):");
            ImGui::Spacing();

            ImGui::InputText("HOST IP", sockHostBuf, sizeof(sockHostBuf));
            ImGui::InputInt("PORT", &sockPort);
            ImGui::InputText("AUTH PASSWORD", sockPassBuf, sizeof(sockPassBuf), ImGuiInputTextFlags_Password);

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::Text("STATUS: %s", socketClient.GetStateString().c_str());
            if (!socketClient.GetLastError().empty()) {
                ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "ERROR: %s", socketClient.GetLastError().c_str());
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            if (socketClient.GetState() == SocketState::Connected) {
                if (ImGui::Button("[ DISCONNECT ]", ImVec2(140, 30))) {
                    socketClient.Disconnect();
                }
            } else {
                if (ImGui::Button("[ CONNECT ]", ImVec2(130, 30))) {
                    socketClient.Connect(sockHostBuf, sockPort, sockPassBuf);
                }
            }

            ImGui::SameLine();
            if (ImGui::Button("[ SPAWN LOCAL DB ENGINE ]", ImVec2(210, 30))) {
                if (SpawnLocalDbServer(sockPort, sockPassBuf)) {
                    toastMessage = "STARTED DB_SERVER.EXE ON PORT " + std::to_string(sockPort);
                    toastTimer = 4.0f;
                }
            }

            ImGui::SameLine();
            if (ImGui::Button("[ CLOSE ]", ImVec2(90, 30))) {
                showSocketModal = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        // =========================================================================
        // Custom Table Generator Modal
        // =========================================================================
        if (showCustomGenModal) {
            ImGui::OpenPopup("GENERATE DYNAMIC MATRIX");
        }

        if (ImGui::BeginPopupModal("GENERATE DYNAMIC MATRIX", &showCustomGenModal, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextColored(ImVec4(0.0f, 0.95f, 0.45f, 1.0f), "> GENERATE PROCEDURAL DATA MATRIX (GPU BENCHMARK):");
            ImGui::Spacing();

            ImGui::InputText("MATRIX NAME", genNameBuf, sizeof(genNameBuf));
            ImGui::SliderInt("COLUMNS (X-AXIS)", &genCols, 5, 60, "%d COLS (H-SCROLL)");
            ImGui::InputInt("ROWS (Y-AXIS)", &genRows, 1000, 50000);
            if (genRows < 10) genRows = 10;
            if (genRows > 1000000) genRows = 1000000;

            ImGui::TextDisabled("Quick Presets:");
            ImGui::SameLine();
            if (ImGui::SmallButton("10K")) { genRows = 10000; }
            ImGui::SameLine();
            if (ImGui::SmallButton("100K")) { genRows = 100000; }
            ImGui::SameLine();
            if (ImGui::SmallButton("500K")) { genRows = 500000; }
            ImGui::SameLine();
            if (ImGui::SmallButton("1,000,000 (1M)")) { genRows = 1000000; }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            if (ImGui::Button("[ GENERATE MATRIX ]", ImVec2(180, 28))) {
                tableMgr.AddCustomTable(genNameBuf, genCols, genRows);
                toastMessage = "ALLOCATED: " + std::to_string(genCols) + "x" + std::to_string(genRows) + " MATRIX";
                toastTimer = 3.5f;
                showCustomGenModal = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("[ CANCEL ]", ImVec2(100, 28))) {
                showCustomGenModal = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        // =========================================================================
        // Column Visibility Config Modal
        // =========================================================================
        if (showColumnVisibilityPopup) {
            ImGui::OpenPopup("CONFIGURE COLUMN VISIBILITY");
        }

        if (ImGui::BeginPopupModal("CONFIGURE COLUMN VISIBILITY", &showColumnVisibilityPopup, ImGuiWindowFlags_AlwaysAutoResize)) {
            if (activeTable) {
                ImGui::TextColored(ImVec4(0.0f, 0.95f, 0.45f, 1.0f), "> TOGGLE COLUMNS: %s", activeTable->name.c_str());
                ImGui::Spacing();

                ImGui::BeginChild("ColScrollList", ImVec2(300, 240), true);
                for (int c = 0; c < (int)activeTable->columns.size(); ++c) {
                    auto& col = activeTable->columns[c];
                    ImGui::Checkbox(col.name.c_str(), &col.visible);
                }
                ImGui::EndChild();
            }
            ImGui::Spacing();
            if (ImGui::Button("[ CLOSE ]", ImVec2(100, 28))) {
                showColumnVisibilityPopup = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        // =========================================================================
        // Asynchronous Sorting Progress Modal Overlay (Zero Thread Lock)
        // =========================================================================
        if (sortEngine.IsRunning()) {
            ImGui::OpenPopup("SORTING_PROGRESS_OVERLAY");
        }

        ImGui::SetNextWindowPos(ImVec2(viewport->GetCenter().x, viewport->GetCenter().y), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(520.0f, 0.0f));
        if (ImGui::BeginPopupModal("SORTING_PROGRESS_OVERLAY", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextColored(ImVec4(0.0f, 0.95f, 0.45f, 1.0f), "⚡ [TILED PARALLEL / GPU SORT IN PROGRESS]");
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::Text("COLUMN   : %s (%s)", sortEngine.GetColumnName().c_str(), sortEngine.GetAscending() ? "ASCENDING" : "DESCENDING");
            ImGui::Text("DATASET  : %zu RECORDS (MULTI-THREADED TILES)", sortEngine.GetTotalRows());
            ImGui::TextColored(ImVec4(0.18f, 0.82f, 1.00f, 1.0f), "STAGE    : %s", sortEngine.GetStageName().c_str());

            ImGui::Spacing();

            float progress = sortEngine.GetProgress();
            char progressBuf[64];
            snprintf(progressBuf, sizeof(progressBuf), "%.1f%%", progress * 100.0f);
            
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.0f, 0.95f, 0.45f, 1.0f));
            ImGui::ProgressBar(progress, ImVec2(-1.0f, 26.0f), progressBuf);
            ImGui::PopStyleColor();

            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.85f, 0.95f, 0.85f, 1.0f), "TIME: %.2fs | RATE: %.2fM ROWS/s", sortEngine.GetElapsedSeconds(), sortEngine.GetRowsPerSecond() / 1e6);
            
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            if (ImGui::Button("[ ❌ CANCEL SORT ]", ImVec2(-1, 32))) {
                sortEngine.Cancel();
                ImGui::CloseCurrentPopup();
            }

            if (!sortEngine.IsRunning()) {
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }

        // =========================================================================
        // Asynchronous Multi-Threaded CSV Ingestion Progress Modal (Zero Thread Lock)
        // =========================================================================
        if (csvLoader.IsRunning()) {
            ImGui::OpenPopup("CSV_IMPORT_PROGRESS_OVERLAY");
        }

        ImGui::SetNextWindowPos(ImVec2(viewport->GetCenter().x, viewport->GetCenter().y), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(540.0f, 0.0f));
        if (ImGui::BeginPopupModal("CSV_IMPORT_PROGRESS_OVERLAY", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextColored(ImVec4(0.0f, 0.95f, 0.45f, 1.0f), "⚡ [GPU COMPUTE SHADER CSV INGESTION (HLSL CS_5_0)]");
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::Text("FILE     : %s (%.1f MB)", csvLoader.GetFilename().c_str(), (double)csvLoader.GetTotalBytes() / (1024.0 * 1024.0));
            ImGui::Text("HARDWARE : %s", csvLoader.IsGpuAccelerated() ? "DIRECTX 11 HLSL CS_5_0 (SIMD GPU PARALLEL SCANNER)" : "MULTI-CORE CPU");
            ImGui::TextColored(ImVec4(0.18f, 0.82f, 1.00f, 1.0f), "STAGE    : %s", csvLoader.GetStageName().c_str());

            ImGui::Spacing();

            float progress = csvLoader.GetProgress();
            char progressBuf[64];
            snprintf(progressBuf, sizeof(progressBuf), "%.1f%%", progress * 100.0f);
            
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.0f, 0.95f, 0.45f, 1.0f));
            ImGui::ProgressBar(progress, ImVec2(-1.0f, 26.0f), progressBuf);
            ImGui::PopStyleColor();

            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.85f, 0.95f, 0.85f, 1.0f), "PARSED: %zu ROWS | TIME: %.2fs | THROUGHPUT: %.1f MB/s",
                               (size_t)csvLoader.GetParsedRowCount(),
                               csvLoader.GetElapsedSeconds(),
                               csvLoader.GetThroughputMBs());
            
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            if (ImGui::Button("[ ❌ CANCEL IMPORT ]", ImVec2(-1, 32))) {
                csvLoader.Cancel();
                ImGui::CloseCurrentPopup();
            }

            if (!csvLoader.IsRunning()) {
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }

        // =========================================================================
        // GPU Compute Data Generator Modal (1M to 100M Scaling)
        // =========================================================================
        if (showGpuGenModal) {
            ImGui::OpenPopup("GPU COMPUTE DATA GENERATOR (HLSL CS_5_0)");
        }

        ImGui::SetNextWindowPos(ImVec2(viewport->GetCenter().x, viewport->GetCenter().y), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(560.0f, 0.0f));
        if (ImGui::BeginPopupModal("GPU COMPUTE DATA GENERATOR (HLSL CS_5_0)", &showGpuGenModal, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextColored(ImVec4(0.0f, 0.95f, 0.45f, 1.0f), "🚀 [DIRECTX 11 COMPUTE SHADER HARDWARE DATA GENERATOR]");
            ImGui::TextDisabled("// Parallel PCG32/Xorshift128+ running on GPU cores (32 bytes/row)");
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::InputText("DATASET NAME", gpuGenNameBuf, sizeof(gpuGenNameBuf));
            ImGui::InputInt("RECORD COUNT", &gpuGenCount, 1000000, 10000000);
            if (gpuGenCount < 10000) gpuGenCount = 10000;
            if (gpuGenCount > 100000000) gpuGenCount = 100000000;

            ImGui::TextDisabled("Quick Scaling Presets:");
            ImGui::SameLine();
            if (ImGui::SmallButton("1M")) { gpuGenCount = 1000000; strcpy_s(gpuGenNameBuf, "GPU_TELEMETRY_1M"); }
            ImGui::SameLine();
            if (ImGui::SmallButton("5M")) { gpuGenCount = 5000000; strcpy_s(gpuGenNameBuf, "GPU_TELEMETRY_5M"); }
            ImGui::SameLine();
            if (ImGui::SmallButton("10M")) { gpuGenCount = 10000000; strcpy_s(gpuGenNameBuf, "GPU_TELEMETRY_10M"); }
            ImGui::SameLine();
            if (ImGui::SmallButton("25M")) { gpuGenCount = 25000000; strcpy_s(gpuGenNameBuf, "GPU_TELEMETRY_25M"); }
            ImGui::SameLine();
            if (ImGui::SmallButton("50M")) { gpuGenCount = 50000000; strcpy_s(gpuGenNameBuf, "GPU_TELEMETRY_50M"); }
            ImGui::SameLine();
            if (ImGui::SmallButton("100,000,000 (100M)")) { gpuGenCount = 100000000; strcpy_s(gpuGenNameBuf, "GPU_TELEMETRY_100M"); }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.0f, 0.95f, 0.45f, 1.0f), "💾 VRAM SPLICING & MEMORY SAFETY (LOW VRAM GPUs)");
            ImGui::Checkbox("Enable GPU VRAM Splicing (Protects <= 1 GB VRAM GPUs from OOM Crash)", &gpuEnableSplicing);
            
            size_t effectiveSlice = (size_t)gpuGenCount;
            if (gpuEnableSplicing) {
                const char* sliceOptions[] = {
                    "64 K Records (~2 MB Peak VRAM) - Ultra-Low VRAM / iGPU",
                    "256 K Records (~8 MB Peak VRAM) - Low VRAM",
                    "1,000,000 Records (~32 MB Peak VRAM) - [RECOMMENDED for 1 GB GPU]",
                    "2,500,000 Records (~80 MB Peak VRAM) - Balanced",
                    "5,000,000 Records (~160 MB Peak VRAM) - High VRAM",
                    "Custom Slice Size..."
                };
                ImGui::Combo("Batch Slice Size", &gpuSlicePreset, sliceOptions, IM_ARRAYSIZE(sliceOptions));

                switch (gpuSlicePreset) {
                case 0: effectiveSlice = 65536; break;
                case 1: effectiveSlice = 262144; break;
                case 2: effectiveSlice = 1000000; break;
                case 3: effectiveSlice = 2500000; break;
                case 4: effectiveSlice = 5000000; break;
                case 5:
                    ImGui::InputInt("Custom Slice Rows", &gpuCustomSliceCount, 100000, 1000000);
                    if (gpuCustomSliceCount < 10000) gpuCustomSliceCount = 10000;
                    if (gpuCustomSliceCount > 10000000) gpuCustomSliceCount = 10000000;
                    effectiveSlice = (size_t)gpuCustomSliceCount;
                    break;
                }
            } else {
                effectiveSlice = (size_t)gpuGenCount;
            }

            size_t peakVramMB = (size_t)((uint64_t)(std::min)(effectiveSlice, (size_t)gpuGenCount) * sizeof(GpuTelemetryRecord) / (1024 * 1024));
            size_t totalRamMB = (size_t)((uint64_t)gpuGenCount * sizeof(GpuTelemetryRecord) / (1024 * 1024));

            if (peakVramMB <= 64) {
                ImGui::TextColored(ImVec4(0.20f, 0.95f, 0.45f, 1.0f), "✔ PEAK GPU VRAM: ~%zu MB  |  TOTAL DATASET: ~%zu MB  [100%% SAFE FOR 1 GB VRAM GPU!]", peakVramMB, totalRamMB);
            } else if (peakVramMB <= 256) {
                ImGui::TextColored(ImVec4(1.00f, 0.85f, 0.20f, 1.0f), "⚠ PEAK GPU VRAM: ~%zu MB  |  TOTAL DATASET: ~%zu MB  [SAFE FOR 1 GB - 2 GB VRAM]", peakVramMB, totalRamMB);
            } else {
                ImGui::TextColored(ImVec4(1.00f, 0.35f, 0.35f, 1.0f), "🚨 PEAK GPU VRAM: ~%zu MB  |  TOTAL DATASET: ~%zu MB  [REQUIRES > 2 GB VRAM]", peakVramMB, totalRamMB);
            }

            if (lastGpuGenTimeMs > 0.0) {
                ImGui::TextColored(ImVec4(0.18f, 0.82f, 1.00f, 1.0f), "LAST DISPATCH: %zu rows in %.2f ms (%.1fM rows/s)",
                                   lastGpuGenCount, lastGpuGenTimeMs, (lastGpuGenCount / (lastGpuGenTimeMs / 1000.0)) / 1e6);
            }

            ImGui::Checkbox("Auto-Free Previous GPU Dataset (Keeps RAM Bounded to 1 Table)", &gpuReplaceExisting);

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            if (ImGui::Button("[ ⚡ DISPATCH GPU COMPUTE KERNEL ]", ImVec2(280, 32))) {
                if (gpuReplaceExisting) {
                    tableMgr.PurgeOldGpuTables();
                    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
                }
                if (gpuDataGen.StartAsyncSession(gpuGenCount, effectiveSlice, gpuGenNameBuf)) {
                    showGpuGenModal = false;
                    ImGui::CloseCurrentPopup();
                } else {
                    toastMessage = "GPU COMPUTE INITIALIZATION FAILED (VRAM)";
                    toastTimer = 4.0f;
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("[ CANCEL ]", ImVec2(100, 32))) {
                showGpuGenModal = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }

        // =========================================================================
        // Step Non-Blocking GPU Generation Session (2 slices per frame for 60 FPS)
        // =========================================================================
        if (gpuDataGen.IsAsyncSessionActive()) {
            bool finished = false;
            std::vector<GpuTelemetryRecord> records;
            double elapsedMs = 0.0;
            gpuDataGen.StepAsyncSession(2, finished, records, elapsedMs);

            if (finished && !records.empty()) {
                lastGpuGenTimeMs = elapsedMs;
                lastGpuGenCount = records.size();
                std::string name = gpuDataGen.GetAsyncTableName();
                tableMgr.AddGpuComputeTable(std::move(records), name, gpuReplaceExisting);
                char buf[256];
                snprintf(buf, sizeof(buf), "GPU GENERATED %zu ROWS IN %.2f ms (%.1fM/s)!",
                         lastGpuGenCount, lastGpuGenTimeMs, (lastGpuGenCount / (lastGpuGenTimeMs / 1000.0)) / 1e6);
                toastMessage = buf;
                toastTimer = 5.0f;
            }
        }

        // =========================================================================
        // GPU GENERATION PROGRESS MODAL OVERLAY (Non-Blocking)
        // =========================================================================
        if (gpuDataGen.IsAsyncSessionActive()) {
            ImGui::OpenPopup("GPU_GENERATING_PROGRESS_OVERLAY");
        }

        ImGui::SetNextWindowPos(ImVec2(viewport->GetCenter().x, viewport->GetCenter().y), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(520.0f, 0.0f));
        if (ImGui::BeginPopupModal("GPU_GENERATING_PROGRESS_OVERLAY", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextColored(ImVec4(0.0f, 0.95f, 0.45f, 1.0f), "🚀 [DIRECTX 11 GPU COMPUTE GENERATION IN PROGRESS]");
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::Text("DATASET  : %s", gpuDataGen.GetAsyncTableName().c_str());
            ImGui::Text("PROGRESS : %zu / %zu RECORDS", gpuDataGen.GetAsyncProcessed(), gpuDataGen.GetAsyncTotal());

            float progress = gpuDataGen.GetAsyncProgress();
            char progressBuf[64];
            snprintf(progressBuf, sizeof(progressBuf), "%.1f%%", progress * 100.0f);

            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.0f, 0.95f, 0.45f, 1.0f));
            ImGui::ProgressBar(progress, ImVec2(-1.0f, 26.0f), progressBuf);
            ImGui::PopStyleColor();

            ImGui::Spacing();
            double elapsedSec = gpuDataGen.GetAsyncElapsedMs() / 1000.0;
            double rate = elapsedSec > 0.001 ? (gpuDataGen.GetAsyncProcessed() / elapsedSec) : 0.0;
            double eta = (rate > 0.0 && gpuDataGen.GetAsyncTotal() > gpuDataGen.GetAsyncProcessed()) 
                         ? ((gpuDataGen.GetAsyncTotal() - gpuDataGen.GetAsyncProcessed()) / rate) : 0.0;
            ImGui::TextColored(ImVec4(0.85f, 0.95f, 0.85f, 1.0f), "TIME: %.2fs | RATE: %.1fM ROWS/s | ETA: %.2fs", elapsedSec, rate / 1e6, eta);

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            if (ImGui::Button("[ ❌ CANCEL GENERATION ]", ImVec2(-1, 32))) {
                gpuDataGen.CancelAsyncSession();
                toastMessage = "GPU GENERATION CANCELLED BY USER";
                toastTimer = 3.0f;
                ImGui::CloseCurrentPopup();
            }

            if (!gpuDataGen.IsAsyncSessionActive()) {
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }

        // =========================================================================
        // Step Non-Blocking GPU Search Session (4 slices per frame = 8M rows/frame)
        // =========================================================================
        if (gpuSearchEngine.IsAsyncActive()) {
            bool finished = false;
            std::vector<uint32_t> matches;
            double elapsedMs = 0.0;
            gpuSearchEngine.StepAsyncSearch(2, finished, matches, elapsedMs);

            if (finished) {
                auto active = tableMgr.GetActiveTable();
                if (active) {
                    active->SetFilteredIndices(std::move(matches), active->sortColumn, active->sortAscending);
                    char buf[256];
                    snprintf(buf, sizeof(buf), "GPU FILTER: MATCHED %zu ROWS IN %.2f ms!",
                             active->filteredRowIndices.size(), elapsedMs);
                    toastMessage = buf;
                    toastTimer = 4.0f;
                }
            }
        }

        // =========================================================================
        // GPU SEARCH PROGRESS MODAL OVERLAY (Non-Blocking)
        // =========================================================================
        if (gpuSearchEngine.IsAsyncActive()) {
            ImGui::OpenPopup("GPU_SEARCH_PROGRESS_OVERLAY");
        }

        ImGui::SetNextWindowPos(ImVec2(viewport->GetCenter().x, viewport->GetCenter().y), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(520.0f, 0.0f));
        if (ImGui::BeginPopupModal("GPU_SEARCH_PROGRESS_OVERLAY", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::TextColored(ImVec4(0.18f, 0.82f, 1.00f, 1.0f), "[ DIRECTX 11 GPU COMPUTE SEARCH IN PROGRESS ]");
            ImGui::Separator();
            ImGui::Spacing();

            ImGui::Text("QUERY    : \"%s\"", gpuSearchEngine.GetQueryText().c_str());
            ImGui::Text("SCANNED  : %zu / %zu RECORDS", gpuSearchEngine.GetProcessedRows(), gpuSearchEngine.GetTotalRows());
            ImGui::Text("MATCHES  : %zu RECORDS FOUND", gpuSearchEngine.GetCurrentMatchCount());

            float progress = gpuSearchEngine.GetProgress();
            char progressBuf[64];
            snprintf(progressBuf, sizeof(progressBuf), "%.1f%%", progress * 100.0f);

            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.18f, 0.82f, 1.00f, 1.0f));
            ImGui::ProgressBar(progress, ImVec2(-1.0f, 26.0f), progressBuf);
            ImGui::PopStyleColor();

            ImGui::Spacing();
            double elapsedSec = gpuSearchEngine.GetElapsedMs() / 1000.0;
            double rate = elapsedSec > 0.001 ? (gpuSearchEngine.GetProcessedRows() / elapsedSec) : 0.0;
            ImGui::TextColored(ImVec4(0.85f, 0.95f, 0.85f, 1.0f), "TIME: %.2fs | SCAN RATE: %.1fM ROWS/s | PEAK VRAM: ~72 MB", elapsedSec, rate / 1e6);

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();

            if (ImGui::Button("[ CANCEL SEARCH ]", ImVec2(-1, 32))) {
                gpuSearchEngine.CancelAsyncSearch();
                toastMessage = "GPU SEARCH CANCELLED BY USER";
                toastTimer = 3.0f;
                ImGui::CloseCurrentPopup();
            }

            if (!gpuSearchEngine.IsAsyncActive()) {
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }

        ImGui::End(); // MainDockHost

        ImGui::Render();
        const float clear_color_with_alpha[4] = { 0.00f, 0.00f, 0.00f, 1.00f };
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear_color_with_alpha);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        g_pSwapChain->Present(vsync ? 1 : 0, 0);
    }

    socketClient.Disconnect();

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    DestroyWindow(hWnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    return 0;
}
