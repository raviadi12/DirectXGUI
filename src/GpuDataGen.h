#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <vector>
#include <string>
#include <cstdint>

struct alignas(4) GpuTelemetryRecord {
    uint32_t recordId;        // 0..3
    uint16_t coreId;          // 4..5 (1..64)
    uint16_t voltage_mv;      // 6..7 (1100..1400 mV)
    uint16_t current_da;      // 8..9 (150..950 deci-Amps, 15.0 - 95.0A)
    uint16_t freq_mhz;        // 10..11 (3600..5800 MHz)
    uint8_t  temp_c;          // 12 (42..90 C)
    uint8_t  status;          // 13 (0: Active, 1: Peak, 2: Burst, 3: Sync)
    uint16_t power_w;         // 14..15 (65..275 W)
    uint16_t bw_gbps;         // 16..17 (400..1300 GB/s)
    uint16_t iops_k;          // 18..19 (800..4000 k)
    uint16_t vec_ops_m;       // 20..21 (2000..10000 M/s)
    uint8_t  miss_k;          // 22 (5..90 k)
    uint8_t  jitter_ps;       // 23 (4..32 ps)
    int8_t   noise_db;        // 24 (-92..-57 dB)
    uint8_t  pad;             // 25
    uint16_t time_sec;        // 26..27
    uint32_t crc32;           // 28..31
};

static_assert(sizeof(GpuTelemetryRecord) == 32, "GpuTelemetryRecord must be exactly 32 bytes");

#include <functional>
#include <chrono>

class GpuComputeGenerator {
public:
    GpuComputeGenerator();
    ~GpuComputeGenerator();

    bool Initialize(ID3D11Device* device, ID3D11DeviceContext* context);
    void Release();

    bool GenerateDataset(size_t totalRecords,
                         std::vector<GpuTelemetryRecord>& outBuffer,
                         double& outGpuTimeMs,
                         size_t sliceSize = 1000000,
                         std::function<void(float progress, size_t generated, size_t total)> progressCb = nullptr);

    // Asynchronous non-blocking per-frame generation session
    bool StartAsyncSession(size_t totalRecords, size_t sliceSize, const std::string& tableName);
    bool StepAsyncSession(size_t slicesPerStep, bool& outFinished, std::vector<GpuTelemetryRecord>& outRecords, double& outElapsedMs);
    void CancelAsyncSession();

    bool IsAsyncSessionActive() const { return m_asyncActive; }
    float GetAsyncProgress() const { return m_asyncTotal > 0 ? (float)m_asyncProcessed / (float)m_asyncTotal : 0.0f; }
    size_t GetAsyncProcessed() const { return m_asyncProcessed; }
    size_t GetAsyncTotal() const { return m_asyncTotal; }
    const std::string& GetAsyncTableName() const { return m_asyncTableName; }
    double GetAsyncElapsedMs() const;

    bool IsInitialized() const { return m_isInitialized; }
    std::string GetGpuName() const { return m_gpuName; }

private:
    bool CreateComputeShader();
    void CleanupSessionBuffers();

    ID3D11Device*           m_pDevice = nullptr;
    ID3D11DeviceContext*    m_pContext = nullptr;
    ID3D11ComputeShader*    m_pComputeShader = nullptr;
    ID3D11Buffer*           m_pConstantBuffer = nullptr;

    // Persistent slice buffers for async session
    ID3D11Buffer*           m_pSliceGpuBuffer = nullptr;
    ID3D11UnorderedAccessView* m_pSliceUAV = nullptr;
    ID3D11Buffer*           m_pSliceStagingBuffer = nullptr;

    bool                    m_asyncActive = false;
    size_t                  m_asyncTotal = 0;
    size_t                  m_asyncSliceCap = 0;
    size_t                  m_asyncProcessed = 0;
    uint32_t                m_asyncSeed = 0;
    std::string             m_asyncTableName = "";
    std::vector<GpuTelemetryRecord> m_asyncBuffer;
    std::chrono::time_point<std::chrono::high_resolution_clock> m_asyncStartTime;

    bool                    m_isInitialized = false;
    std::string             m_gpuName = "DirectX 11 GPU Compute";
};
