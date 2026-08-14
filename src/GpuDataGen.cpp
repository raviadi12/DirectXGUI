#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "GpuDataGen.h"
#include <algorithm>
#include <chrono>
#include <iostream>

static const char* g_csSource = R"(
struct GpuTelemetryRecord {
    uint recordId;
    uint coreId_volt;       // low 16: coreId, high 16: voltage_mv
    uint current_freq;      // low 16: current_da, high 16: freq_mhz
    uint temp_stat_power;   // byte 0: temp_c, byte 1: status, high 16: power_w
    uint bw_iops;           // low 16: bw_gbps, high 16: iops_k
    uint vec_miss_jit;      // low 16: vec_ops_m, byte 2: miss_k, byte 3: jitter_ps
    uint noise_pad_time;    // byte 0: noise_db, byte 1: pad, high 16: time_sec
    uint crc32;
};

cbuffer GenParams : register(b0) {
    uint g_TotalRecords;
    uint g_Seed;
    uint g_BaseOffset;
    uint g_Pad;
};

RWStructuredBuffer<GpuTelemetryRecord> g_Output : register(u0);

uint PCG32(inout uint state) {
    uint oldstate = state;
    state = oldstate * 747796405u + 2891336453u;
    uint word = ((oldstate >> ((oldstate >> 28u) + 4u)) ^ oldstate) * 277803737u;
    return (word >> 22u) ^ word;
}

[numthreads(256, 1, 1)]
void CSMain(uint3 DTid : SV_DispatchThreadID) {
    uint idx = DTid.x;
    if (idx >= g_TotalRecords) return;

    uint globalId = g_BaseOffset + idx + 1;
    uint rng = globalId * 1664525u + g_Seed + 1013904223u;

    uint r1 = PCG32(rng);
    uint r2 = PCG32(rng);
    uint r3 = PCG32(rng);
    uint r4 = PCG32(rng);

    uint core = 1 + (r1 % 64);
    uint volt = 1100 + ((r1 >> 6) % 300);
    uint curr = 150 + (r2 % 800);
    uint freq = 3600 + ((r2 >> 10) % 2200);
    uint temp = 42 + (r3 % 48);
    uint stat = (r3 >> 6) % 4;
    uint pwr = 65 + ((r3 >> 8) % 210);
    uint bw = 400 + (r4 % 900);
    uint iops = 800 + ((r4 >> 10) % 3200);
    uint vecOps = 2000 + ((r1 ^ r2) % 8000);
    uint miss = 5 + ((r3 ^ r4) % 85);
    uint jitter = 4 + (((r1 + r3) >> 4) % 28);
    uint noise = (uint)((int)(-92 + (int)((r2 + r4) % 35)) & 0xFF);
    uint timeSec = (globalId / 1000) % 65535;
    uint crc = (globalId * 2654435761u) ^ (r1 * 1013904223u);

    GpuTelemetryRecord rec;
    rec.recordId = globalId;
    rec.coreId_volt = (core & 0xFFFF) | ((volt & 0xFFFF) << 16);
    rec.current_freq = (curr & 0xFFFF) | ((freq & 0xFFFF) << 16);
    rec.temp_stat_power = (temp & 0xFF) | ((stat & 0xFF) << 8) | ((pwr & 0xFFFF) << 16);
    rec.bw_iops = (bw & 0xFFFF) | ((iops & 0xFFFF) << 16);
    rec.vec_miss_jit = (vecOps & 0xFFFF) | ((miss & 0xFF) << 16) | ((jitter & 0xFF) << 24);
    rec.noise_pad_time = (noise & 0xFF) | ((timeSec & 0xFFFF) << 16);
    rec.crc32 = crc;

    g_Output[idx] = rec;
}
)";

struct CBufferParams {
    uint32_t totalRecords;
    uint32_t seed;
    uint32_t baseOffset;
    uint32_t pad;
};

GpuComputeGenerator::GpuComputeGenerator() {
}

GpuComputeGenerator::~GpuComputeGenerator() {
    Release();
}

void GpuComputeGenerator::Release() {
    if (m_pConstantBuffer) { m_pConstantBuffer->Release(); m_pConstantBuffer = nullptr; }
    if (m_pComputeShader) { m_pComputeShader->Release(); m_pComputeShader = nullptr; }
    m_isInitialized = false;
}

bool GpuComputeGenerator::CreateComputeShader() {
    if (!m_pDevice) return false;

    ID3DBlob* pBlob = nullptr;
    ID3DBlob* pErrorBlob = nullptr;
    HRESULT hr = D3DCompile(g_csSource, strlen(g_csSource), "DataGenCS", nullptr, nullptr, "CSMain", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pBlob, &pErrorBlob);
    if (FAILED(hr)) {
        if (pErrorBlob) {
            OutputDebugStringA((char*)pErrorBlob->GetBufferPointer());
            pErrorBlob->Release();
        }
        return false;
    }

    hr = m_pDevice->CreateComputeShader(pBlob->GetBufferPointer(), pBlob->GetBufferSize(), nullptr, &m_pComputeShader);
    pBlob->Release();
    if (FAILED(hr)) return false;

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = sizeof(CBufferParams);
    cbDesc.Usage = D3D11_USAGE_DYNAMIC;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = m_pDevice->CreateBuffer(&cbDesc, nullptr, &m_pConstantBuffer);
    return SUCCEEDED(hr);
}

bool GpuComputeGenerator::Initialize(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (!device || !context) return false;
    m_pDevice = device;
    m_pContext = context;

    if (!CreateComputeShader()) {
        return false;
    }

    m_isInitialized = true;
    return true;
}

bool GpuComputeGenerator::GenerateDataset(size_t totalRecords,
                                         std::vector<GpuTelemetryRecord>& outBuffer,
                                         double& outGpuTimeMs,
                                         size_t sliceSize,
                                         std::function<void(float progress, size_t generated, size_t total)> progressCb)
{
    if (!m_isInitialized || !m_pDevice || !m_pContext || totalRecords == 0) {
        return false;
    }

    if (sliceSize < 65536) sliceSize = 65536; // Min 64K records (~2MB)
    if (sliceSize > 10000000) sliceSize = 10000000; // Max 10M records (~320MB)
    size_t actualSliceCap = (std::min)(sliceSize, totalRecords);

    // Pre-allocate single reusable GPU Output Buffer (UAV) & Staging Buffer with auto-downscaling fallback for low VRAM GPUs
    ID3D11Buffer* pGpuBuffer = nullptr;
    ID3D11UnorderedAccessView* pUAV = nullptr;
    ID3D11Buffer* pStagingBuffer = nullptr;

    while (actualSliceCap >= 65536) {
        D3D11_BUFFER_DESC bufDesc{};
        bufDesc.ByteWidth = (UINT)(actualSliceCap * sizeof(GpuTelemetryRecord));
        bufDesc.Usage = D3D11_USAGE_DEFAULT;
        bufDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
        bufDesc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bufDesc.StructureByteStride = sizeof(GpuTelemetryRecord);

        HRESULT hr = m_pDevice->CreateBuffer(&bufDesc, nullptr, &pGpuBuffer);
        if (FAILED(hr)) {
            actualSliceCap /= 2; // Auto-fallback for lower VRAM
            continue;
        }

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
        uavDesc.Format = DXGI_FORMAT_UNKNOWN;
        uavDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        uavDesc.Buffer.FirstElement = 0;
        uavDesc.Buffer.NumElements = (UINT)actualSliceCap;

        hr = m_pDevice->CreateUnorderedAccessView(pGpuBuffer, &uavDesc, &pUAV);
        if (FAILED(hr)) {
            pGpuBuffer->Release();
            pGpuBuffer = nullptr;
            actualSliceCap /= 2;
            continue;
        }

        D3D11_BUFFER_DESC stagingDesc{};
        stagingDesc.ByteWidth = (UINT)(actualSliceCap * sizeof(GpuTelemetryRecord));
        stagingDesc.Usage = D3D11_USAGE_STAGING;
        stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        stagingDesc.BindFlags = 0;

        hr = m_pDevice->CreateBuffer(&stagingDesc, nullptr, &pStagingBuffer);
        if (FAILED(hr)) {
            pUAV->Release(); pUAV = nullptr;
            pGpuBuffer->Release(); pGpuBuffer = nullptr;
            actualSliceCap /= 2;
            continue;
        }

        break; // Successfully allocated persistent slice buffer pair
    }

    if (!pGpuBuffer || !pUAV || !pStagingBuffer) {
        return false;
    }

    auto startClock = std::chrono::high_resolution_clock::now();
    outBuffer.resize(totalRecords);

    size_t processed = 0;
    uint32_t seed = (uint32_t)std::chrono::high_resolution_clock::now().time_since_epoch().count();

    while (processed < totalRecords) {
        size_t curChunk = (std::min)(actualSliceCap, totalRecords - processed);

        // 1. Update Constant Buffer
        D3D11_MAPPED_SUBRESOURCE mappedCB{};
        if (SUCCEEDED(m_pContext->Map(m_pConstantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedCB))) {
            CBufferParams* cb = (CBufferParams*)mappedCB.pData;
            cb->totalRecords = (uint32_t)curChunk;
            cb->seed = seed + (uint32_t)processed;
            cb->baseOffset = (uint32_t)processed;
            cb->pad = 0;
            m_pContext->Unmap(m_pConstantBuffer, 0);
        }

        // 2. Dispatch Compute Shader
        m_pContext->CSSetShader(m_pComputeShader, nullptr, 0);
        m_pContext->CSSetConstantBuffers(0, 1, &m_pConstantBuffer);
        ID3D11UnorderedAccessView* uavs[] = { pUAV };
        m_pContext->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);

        UINT threadGroups = (UINT)((curChunk + 255) / 256);
        m_pContext->Dispatch(threadGroups, 1, 1);

        // 3. Unbind UAV
        ID3D11UnorderedAccessView* nullUAV[] = { nullptr };
        m_pContext->CSSetUnorderedAccessViews(0, 1, nullUAV, nullptr);

        // 4. Copy Sliced Buffer to Staging Buffer for Fast Readback
        if (curChunk == actualSliceCap) {
            m_pContext->CopyResource(pStagingBuffer, pGpuBuffer);
        } else {
            D3D11_BOX box{};
            box.left = 0;
            box.right = (UINT)(curChunk * sizeof(GpuTelemetryRecord));
            box.top = 0; box.bottom = 1;
            box.front = 0; box.back = 1;
            m_pContext->CopySubresourceRegion(pStagingBuffer, 0, 0, 0, 0, pGpuBuffer, 0, &box);
        }

        D3D11_MAPPED_SUBRESOURCE mappedStaging{};
        if (SUCCEEDED(m_pContext->Map(pStagingBuffer, 0, D3D11_MAP_READ, 0, &mappedStaging))) {
            memcpy(outBuffer.data() + processed, mappedStaging.pData, curChunk * sizeof(GpuTelemetryRecord));
            m_pContext->Unmap(pStagingBuffer, 0);
        }

        processed += curChunk;

        if (progressCb) {
            float progress = (float)processed / (float)totalRecords;
            progressCb(progress, processed, totalRecords);
        }
    }

    pStagingBuffer->Release();
    pUAV->Release();
    pGpuBuffer->Release();

    auto endClock = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double, std::milli> elapsedMs = endClock - startClock;
    outGpuTimeMs = elapsedMs.count();

    return true;
}

void GpuComputeGenerator::CleanupSessionBuffers() {
    if (m_pSliceStagingBuffer) { m_pSliceStagingBuffer->Release(); m_pSliceStagingBuffer = nullptr; }
    if (m_pSliceUAV) { m_pSliceUAV->Release(); m_pSliceUAV = nullptr; }
    if (m_pSliceGpuBuffer) { m_pSliceGpuBuffer->Release(); m_pSliceGpuBuffer = nullptr; }
}

bool GpuComputeGenerator::StartAsyncSession(size_t totalRecords, size_t sliceSize, const std::string& tableName) {
    if (!m_isInitialized || !m_pDevice || !m_pContext || totalRecords == 0) {
        return false;
    }

    CleanupSessionBuffers();

    if (sliceSize < 65536) sliceSize = 65536;
    if (sliceSize > 10000000) sliceSize = 10000000;
    size_t actualSliceCap = (std::min)(sliceSize, totalRecords);

    while (actualSliceCap >= 65536) {
        D3D11_BUFFER_DESC bufDesc{};
        bufDesc.ByteWidth = (UINT)(actualSliceCap * sizeof(GpuTelemetryRecord));
        bufDesc.Usage = D3D11_USAGE_DEFAULT;
        bufDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
        bufDesc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bufDesc.StructureByteStride = sizeof(GpuTelemetryRecord);

        HRESULT hr = m_pDevice->CreateBuffer(&bufDesc, nullptr, &m_pSliceGpuBuffer);
        if (FAILED(hr)) {
            actualSliceCap /= 2;
            continue;
        }

        D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
        uavDesc.Format = DXGI_FORMAT_UNKNOWN;
        uavDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        uavDesc.Buffer.FirstElement = 0;
        uavDesc.Buffer.NumElements = (UINT)actualSliceCap;

        hr = m_pDevice->CreateUnorderedAccessView(m_pSliceGpuBuffer, &uavDesc, &m_pSliceUAV);
        if (FAILED(hr)) {
            m_pSliceGpuBuffer->Release();
            m_pSliceGpuBuffer = nullptr;
            actualSliceCap /= 2;
            continue;
        }

        D3D11_BUFFER_DESC stagingDesc{};
        stagingDesc.ByteWidth = (UINT)(actualSliceCap * sizeof(GpuTelemetryRecord));
        stagingDesc.Usage = D3D11_USAGE_STAGING;
        stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        stagingDesc.BindFlags = 0;

        hr = m_pDevice->CreateBuffer(&stagingDesc, nullptr, &m_pSliceStagingBuffer);
        if (FAILED(hr)) {
            m_pSliceUAV->Release(); m_pSliceUAV = nullptr;
            m_pSliceGpuBuffer->Release(); m_pSliceGpuBuffer = nullptr;
            actualSliceCap /= 2;
            continue;
        }

        break;
    }

    if (!m_pSliceGpuBuffer || !m_pSliceUAV || !m_pSliceStagingBuffer) {
        return false;
    }

    m_asyncActive = true;
    m_asyncTotal = totalRecords;
    m_asyncSliceCap = actualSliceCap;
    m_asyncProcessed = 0;
    m_asyncSeed = (uint32_t)std::chrono::high_resolution_clock::now().time_since_epoch().count();
    m_asyncTableName = tableName;
    m_asyncBuffer.clear();
    m_asyncBuffer.reserve(actualSliceCap * 4); // Lightweight initial reserve
    m_asyncStartTime = std::chrono::high_resolution_clock::now();

    return true;
}

bool GpuComputeGenerator::StepAsyncSession(size_t slicesPerStep, bool& outFinished, std::vector<GpuTelemetryRecord>& outRecords, double& outElapsedMs) {
    if (!m_asyncActive || !m_pSliceGpuBuffer || !m_pSliceUAV || !m_pSliceStagingBuffer) {
        outFinished = true;
        return false;
    }

    if (slicesPerStep < 1) slicesPerStep = 1;

    for (size_t s = 0; s < slicesPerStep && m_asyncProcessed < m_asyncTotal; ++s) {
        size_t curChunk = (std::min)(m_asyncSliceCap, m_asyncTotal - m_asyncProcessed);

        // 1. Update Constant Buffer
        D3D11_MAPPED_SUBRESOURCE mappedCB{};
        if (SUCCEEDED(m_pContext->Map(m_pConstantBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedCB))) {
            CBufferParams* cb = (CBufferParams*)mappedCB.pData;
            cb->totalRecords = (uint32_t)curChunk;
            cb->seed = m_asyncSeed + (uint32_t)m_asyncProcessed;
            cb->baseOffset = (uint32_t)m_asyncProcessed;
            cb->pad = 0;
            m_pContext->Unmap(m_pConstantBuffer, 0);
        }

        // 2. Dispatch Compute Shader
        m_pContext->CSSetShader(m_pComputeShader, nullptr, 0);
        m_pContext->CSSetConstantBuffers(0, 1, &m_pConstantBuffer);
        ID3D11UnorderedAccessView* uavs[] = { m_pSliceUAV };
        m_pContext->CSSetUnorderedAccessViews(0, 1, uavs, nullptr);

        UINT threadGroups = (UINT)((curChunk + 255) / 256);
        m_pContext->Dispatch(threadGroups, 1, 1);

        // 3. Unbind UAV
        ID3D11UnorderedAccessView* nullUAV[] = { nullptr };
        m_pContext->CSSetUnorderedAccessViews(0, 1, nullUAV, nullptr);

        // 4. Copy Sliced Buffer to Staging Buffer
        if (curChunk == m_asyncSliceCap) {
            m_pContext->CopyResource(m_pSliceStagingBuffer, m_pSliceGpuBuffer);
        } else {
            D3D11_BOX box{};
            box.left = 0;
            box.right = (UINT)(curChunk * sizeof(GpuTelemetryRecord));
            box.top = 0; box.bottom = 1;
            box.front = 0; box.back = 1;
            m_pContext->CopySubresourceRegion(m_pSliceStagingBuffer, 0, 0, 0, 0, m_pSliceGpuBuffer, 0, &box);
        }

        D3D11_MAPPED_SUBRESOURCE mappedStaging{};
        if (SUCCEEDED(m_pContext->Map(m_pSliceStagingBuffer, 0, D3D11_MAP_READ, 0, &mappedStaging))) {
            size_t currentEnd = m_asyncBuffer.size();
            m_asyncBuffer.resize(currentEnd + curChunk);
            memcpy(m_asyncBuffer.data() + currentEnd, mappedStaging.pData, curChunk * sizeof(GpuTelemetryRecord));
            m_pContext->Unmap(m_pSliceStagingBuffer, 0);
        }

        m_asyncProcessed += curChunk;
    }

    if (m_asyncProcessed >= m_asyncTotal) {
        outFinished = true;
        outRecords = std::move(m_asyncBuffer);
        outElapsedMs = GetAsyncElapsedMs();
        m_asyncActive = false;
        CleanupSessionBuffers();
    } else {
        outFinished = false;
        outElapsedMs = GetAsyncElapsedMs();
    }

    return true;
}

void GpuComputeGenerator::CancelAsyncSession() {
    if (m_asyncActive) {
        m_asyncActive = false;
        m_asyncBuffer.clear();
        m_asyncBuffer.shrink_to_fit();
        CleanupSessionBuffers();
    }
}

double GpuComputeGenerator::GetAsyncElapsedMs() const {
    if (!m_asyncActive && m_asyncProcessed == 0) return 0.0;
    auto now = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double, std::milli> ms = now - m_asyncStartTime;
    return ms.count();
}
