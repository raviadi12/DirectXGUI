#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <vector>
#include <string>
#include <cstdint>
#include <chrono>
#include "GpuDataGen.h"

class DataTable;

struct GpuSearchQuery {
    std::string rawQuery;
    uint32_t matchStatusMask = 0;   // bit 0: Active, bit 1: Peak, bit 2: Burst, bit 3: Sync
    uint32_t matchAllCores = 0;
    uint32_t matchAllRows = 0;
    uint32_t hasCoreQuery = 0;
    uint32_t queryCoreId = 0;
    uint32_t hasRowQuery = 0;
    uint32_t queryRowId = 0;
    uint32_t hasHexQuery = 0;
    uint32_t queryHexVal = 0;
    uint32_t queryHexMask = 0;

    // Fixed-Point Target Ranges (Integer precision for GPU execution)
    uint32_t hasFreqQuery = 0;
    uint32_t queryFreqMin = 0;
    uint32_t queryFreqMax = 0;

    uint32_t hasVoltQuery = 0;
    uint32_t queryVoltMin = 0;
    uint32_t queryVoltMax = 0;

    uint32_t hasCurrQuery = 0;
    uint32_t queryCurrMin = 0;
    uint32_t queryCurrMax = 0;

    uint32_t hasUnitQuery = 0;
    uint32_t unitColType = 0;  // 5: temp, 6: power, 7: bw, 8: iops, 9: vec, 10: miss, 11: jit, 12: noise
    uint32_t unitValMin = 0;
    uint32_t unitValMax = 0;

    // Generic Integer Query
    uint32_t hasNumericQuery = 0;
    uint32_t queryIntVal = 0;
    uint32_t queryIntDigits = 0;
    bool matchAll = false;
};

class GpuSearchEngine {
public:
    GpuSearchEngine();
    ~GpuSearchEngine();

    bool Initialize(ID3D11Device* device, ID3D11DeviceContext* context);
    void Release();

    // Parse user input text into GPU search query parameters
    static GpuSearchQuery ParseQuery(const std::string& query);

    // Asynchronous non-blocking per-frame search session
    bool StartAsyncSearch(const std::vector<GpuTelemetryRecord>& records,
                          const std::string& query,
                          size_t sliceSize = 2000000);
    
    bool StepAsyncSearch(size_t slicesPerStep,
                         bool& outFinished,
                         std::vector<uint32_t>& outMatches,
                         double& outElapsedMs);

    void CancelAsyncSearch();

    bool IsAsyncActive() const { return m_asyncActive; }
    float GetProgress() const { return m_asyncTotalRows > 0 ? (float)m_asyncProcessedRows / (float)m_asyncTotalRows : 0.0f; }
    size_t GetProcessedRows() const { return m_asyncProcessedRows; }
    size_t GetTotalRows() const { return m_asyncTotalRows; }
    size_t GetCurrentMatchCount() const { return m_accumulatedMatches.size(); }
    const std::string& GetQueryText() const { return m_queryText; }
    double GetElapsedMs() const;

    bool IsInitialized() const { return m_isInitialized; }

private:
    bool CreateComputeShader();
    bool AllocateSessionBuffers(size_t sliceSize);
    void CleanupSessionBuffers();

    ID3D11Device*               m_pDevice = nullptr;
    ID3D11DeviceContext*        m_pContext = nullptr;
    ID3D11ComputeShader*        m_pComputeShader = nullptr;
    ID3D11Buffer*               m_pConstantBuffer = nullptr;

    // Sliced session resources (bounded to <= 75 MB VRAM)
    size_t                      m_allocatedSliceSize = 0;
    ID3D11Buffer*               m_pInputBuffer = nullptr;
    ID3D11ShaderResourceView*   m_pInputSRV = nullptr;

    ID3D11Buffer*               m_pMatchesBuffer = nullptr;
    ID3D11UnorderedAccessView*  m_pMatchesUAV = nullptr;
    ID3D11Buffer*               m_pMatchesStaging = nullptr;

    ID3D11Buffer*               m_pCounterBuffer = nullptr;
    ID3D11UnorderedAccessView*  m_pCounterUAV = nullptr;
    ID3D11Buffer*               m_pCounterStaging = nullptr;

    // Session State
    bool                        m_isInitialized = false;
    bool                        m_asyncActive = false;
    bool                        m_cancelRequested = false;
    std::string                 m_queryText;
    GpuSearchQuery              m_parsedQuery;
    const std::vector<GpuTelemetryRecord>* m_pTargetRecords = nullptr;
    size_t                      m_asyncTotalRows = 0;
    size_t                      m_asyncProcessedRows = 0;
    size_t                      m_asyncSliceSize = 2000000;
    std::chrono::high_resolution_clock::time_point m_startTime;
    std::vector<uint32_t>       m_accumulatedMatches;
};
