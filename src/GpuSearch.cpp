#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "GpuSearch.h"
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <iostream>
#include <cmath>

static const char* g_searchCsSource = R"(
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

cbuffer CBufferSearchParams : register(b0) {
    uint g_SliceRecordCount;
    uint g_SliceBaseRow;
    uint g_MatchStatusMask;
    uint g_MatchAllCores;
    uint g_MatchAllRows;
    uint g_HasCoreQuery;
    uint g_QueryCoreId;
    uint g_HasRowQuery;
    uint g_QueryRowId;
    uint g_HasHexQuery;
    uint g_QueryHexVal;
    uint g_QueryHexMask;

    uint g_HasFreqQuery;
    uint g_QueryFreqMin;
    uint g_QueryFreqMax;

    uint g_HasVoltQuery;
    uint g_QueryVoltMin;
    uint g_QueryVoltMax;

    uint g_HasCurrQuery;
    uint g_QueryCurrMin;
    uint g_QueryCurrMax;

    uint g_HasUnitQuery;
    uint g_UnitColType;
    uint g_UnitValMin;
    uint g_UnitValMax;

    uint g_HasNumericQuery;
    uint g_QueryIntVal;
    uint g_QueryIntDigits;
    uint g_MatchAll;
    uint g_Pad0;
    uint g_Pad1;
    uint g_Pad2;
};

StructuredBuffer<GpuTelemetryRecord> g_Records : register(t0);
RWStructuredBuffer<uint> g_Matches : register(u0);
RWStructuredBuffer<uint> g_Counter : register(u1);

bool MatchesSubstr(uint val, uint sub, uint subLen) {
    if (val == sub) return true;
    if (sub == 0) return false;
    uint divisor = 1;
    [unroll]
    for (uint k = 0; k < 8; ++k) {
        if (k < subLen) divisor *= 10;
    }
    while (val > 0) {
        if ((val % divisor) == sub) return true;
        val /= 10;
    }
    return false;
}

[numthreads(256, 1, 1)]
void CS_SearchTelemetry(uint3 DTid : SV_DispatchThreadID) {
    uint idx = DTid.x;
    if (idx >= g_SliceRecordCount) return;

    if (g_MatchAll > 0) {
        uint writePos = 0;
        InterlockedAdd(g_Counter[0], 1, writePos);
        if (writePos < g_SliceRecordCount) {
            g_Matches[writePos] = g_SliceBaseRow + idx;
        }
        return;
    }

    GpuTelemetryRecord rec = g_Records[idx];
    
    // Unpack fields
    uint recId = rec.recordId;
    uint core = rec.coreId_volt & 0xFFFF;
    uint volt = (rec.coreId_volt >> 16) & 0xFFFF;
    uint curr = rec.current_freq & 0xFFFF;
    uint freq = (rec.current_freq >> 16) & 0xFFFF;
    uint temp = rec.temp_stat_power & 0xFF;
    uint stat = (rec.temp_stat_power >> 8) & 0xFF;
    uint pwr  = (rec.temp_stat_power >> 16) & 0xFFFF;
    uint bw   = rec.bw_iops & 0xFFFF;
    uint iops = (rec.bw_iops >> 16) & 0xFFFF;
    uint vec  = rec.vec_miss_jit & 0xFFFF;
    uint miss = (rec.vec_miss_jit >> 16) & 0xFF;
    uint jit  = (rec.vec_miss_jit >> 24) & 0xFF;
    int  noise= (int)((rec.noise_pad_time) & 0xFF);
    if (noise > 127) noise -= 256;
    uint crc  = rec.crc32;

    bool isMatch = false;

    // 1. Status Mask Match (Active:1, Peak:2, Burst:4, Sync:8)
    if (g_MatchStatusMask > 0) {
        if ((g_MatchStatusMask & (1u << (stat % 4))) != 0) {
            isMatch = true;
        }
    }

    // 2. All Cores or All Rows token match
    if (!isMatch && (g_MatchAllCores > 0 || g_MatchAllRows > 0)) {
        isMatch = true;
    }

    // 3. Specific Core Query (e.g. "CORE-34" -> matches core 34 only!)
    if (!isMatch && g_HasCoreQuery > 0) {
        if (core == g_QueryCoreId) {
            isMatch = true;
        }
    }

    // 4. Specific Row ID Query (e.g. "ROW-0007618" or "0007618" -> matches recordId 7618 only!)
    if (!isMatch && g_HasRowQuery > 0) {
        if (recId == g_QueryRowId) {
            isMatch = true;
        }
    }

    // 5. Hex query in CRC32 (e.g. "0x1A2B")
    if (!isMatch && g_HasHexQuery > 0) {
        if ((crc & g_QueryHexMask) == g_QueryHexVal) {
            isMatch = true;
        }
    }

    // 6. CPU Frequency Range Query (in MHz units, e.g. "3.6 GHz", "3.60", "4.25")
    if (!isMatch && g_HasFreqQuery > 0) {
        if (freq >= g_QueryFreqMin && freq <= g_QueryFreqMax) {
            isMatch = true;
        }
    }

    // 7. Voltage Range Query (in mV units, e.g. "1.25 V", "1.250")
    if (!isMatch && g_HasVoltQuery > 0) {
        if (volt >= g_QueryVoltMin && volt <= g_QueryVoltMax) {
            isMatch = true;
        }
    }

    // 8. Current Range Query (in dA units, e.g. "45.2 A")
    if (!isMatch && g_HasCurrQuery > 0) {
        if (curr >= g_QueryCurrMin && curr <= g_QueryCurrMax) {
            isMatch = true;
        }
    }

    // 9. Unit Specific Query (Temp, Power, BW, IOPS, Vec, Miss, Jitter, Noise)
    if (!isMatch && g_HasUnitQuery > 0) {
        if (g_UnitColType == 5 && temp >= g_UnitValMin && temp <= g_UnitValMax) isMatch = true;
        else if (g_UnitColType == 6 && pwr >= g_UnitValMin && pwr <= g_UnitValMax) isMatch = true;
        else if (g_UnitColType == 7 && bw >= g_UnitValMin && bw <= g_UnitValMax) isMatch = true;
        else if (g_UnitColType == 8 && iops >= g_UnitValMin && iops <= g_UnitValMax) isMatch = true;
        else if (g_UnitColType == 9 && vec >= g_UnitValMin && vec <= g_UnitValMax) isMatch = true;
        else if (g_UnitColType == 10 && miss >= g_UnitValMin && miss <= g_UnitValMax) isMatch = true;
        else if (g_UnitColType == 11 && jit >= g_UnitValMin && jit <= g_UnitValMax) isMatch = true;
        else if (g_UnitColType == 12 && (uint)abs(noise) >= g_UnitValMin && (uint)abs(noise) <= g_UnitValMax) isMatch = true;
    }

    // 10. Generic Integer Substring Query across all numerical fields
    if (!isMatch && g_HasNumericQuery > 0) {
        uint target = g_QueryIntVal;
        uint d = g_QueryIntDigits;
        if (recId == target || core == target || volt == target || 
            curr == target || freq == target || temp == target || 
            pwr == target || bw == target || iops == target || 
            vec == target || miss == target || jit == target) {
            isMatch = true;
        } else if (d <= 7) {
            if (MatchesSubstr(recId, target, d) || MatchesSubstr(volt, target, d) ||
                MatchesSubstr(freq, target, d) || MatchesSubstr(pwr, target, d) ||
                MatchesSubstr(bw, target, d) || MatchesSubstr(iops, target, d) ||
                MatchesSubstr(vec, target, d) || MatchesSubstr(curr, target, d)) {
                isMatch = true;
            }
        }
    }

    if (isMatch) {
        uint writePos = 0;
        InterlockedAdd(g_Counter[0], 1, writePos);
        if (writePos < g_SliceRecordCount) {
            g_Matches[writePos] = g_SliceBaseRow + idx;
        }
    }
}
)";

struct CBufferSearchParamsLayout {
    uint32_t g_SliceRecordCount;
    uint32_t g_SliceBaseRow;
    uint32_t g_MatchStatusMask;
    uint32_t g_MatchAllCores;
    uint32_t g_MatchAllRows;
    uint32_t g_HasCoreQuery;
    uint32_t g_QueryCoreId;
    uint32_t g_HasRowQuery;
    uint32_t g_QueryRowId;
    uint32_t g_HasHexQuery;
    uint32_t g_QueryHexVal;
    uint32_t g_QueryHexMask;

    uint32_t g_HasFreqQuery;
    uint32_t g_QueryFreqMin;
    uint32_t g_QueryFreqMax;

    uint32_t g_HasVoltQuery;
    uint32_t g_QueryVoltMin;
    uint32_t g_QueryVoltMax;

    uint32_t g_HasCurrQuery;
    uint32_t g_QueryCurrMin;
    uint32_t g_QueryCurrMax;

    uint32_t g_HasUnitQuery;
    uint32_t g_UnitColType;
    uint32_t g_UnitValMin;
    uint32_t g_UnitValMax;

    uint32_t g_HasNumericQuery;
    uint32_t g_QueryIntVal;
    uint32_t g_QueryIntDigits;
    uint32_t g_MatchAll;
    uint32_t g_Pad0;
    uint32_t g_Pad1;
    uint32_t g_Pad2;
};

GpuSearchEngine::GpuSearchEngine() {}

GpuSearchEngine::~GpuSearchEngine() {
    Release();
}

bool GpuSearchEngine::Initialize(ID3D11Device* device, ID3D11DeviceContext* context) {
    if (!device || !context) return false;
    m_pDevice = device;
    m_pContext = context;

    if (!CreateComputeShader()) {
        std::cerr << "[GpuSearchEngine] Failed to compile compute shader" << std::endl;
        return false;
    }

    m_isInitialized = true;
    return true;
}

void GpuSearchEngine::Release() {
    CleanupSessionBuffers();
    if (m_pConstantBuffer) { m_pConstantBuffer->Release(); m_pConstantBuffer = nullptr; }
    if (m_pComputeShader) { m_pComputeShader->Release(); m_pComputeShader = nullptr; }
    m_isInitialized = false;
}

bool GpuSearchEngine::CreateComputeShader() {
    UINT compileFlags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
    ID3DBlob* pBlob = nullptr;
    ID3DBlob* pErrorBlob = nullptr;

    HRESULT hr = D3DCompile(
        g_searchCsSource,
        strlen(g_searchCsSource),
        "GpuSearchCS.hlsl",
        nullptr,
        D3D_COMPILE_STANDARD_FILE_INCLUDE,
        "CS_SearchTelemetry",
        "cs_5_0",
        compileFlags,
        0,
        &pBlob,
        &pErrorBlob
    );

    if (FAILED(hr)) {
        if (pErrorBlob) {
            std::cerr << "[GpuSearchEngine] HLSL Error: " << (char*)pErrorBlob->GetBufferPointer() << std::endl;
            pErrorBlob->Release();
        }
        return false;
    }
    if (pErrorBlob) pErrorBlob->Release();

    hr = m_pDevice->CreateComputeShader(pBlob->GetBufferPointer(), pBlob->GetBufferSize(), nullptr, &m_pComputeShader);
    pBlob->Release();
    if (FAILED(hr)) return false;

    // Create Constant Buffer (strictly multiple of 16 bytes)
    D3D11_BUFFER_DESC cbDesc = {};
    cbDesc.ByteWidth = (UINT)(((sizeof(CBufferSearchParamsLayout) + 15) / 16) * 16);
    cbDesc.Usage = D3D11_USAGE_DEFAULT;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cbDesc.CPUAccessFlags = 0;

    hr = m_pDevice->CreateBuffer(&cbDesc, nullptr, &m_pConstantBuffer);
    return SUCCEEDED(hr);
}

void GpuSearchEngine::CleanupSessionBuffers() {
    if (m_pInputSRV) { m_pInputSRV->Release(); m_pInputSRV = nullptr; }
    if (m_pInputBuffer) { m_pInputBuffer->Release(); m_pInputBuffer = nullptr; }
    if (m_pMatchesUAV) { m_pMatchesUAV->Release(); m_pMatchesUAV = nullptr; }
    if (m_pMatchesBuffer) { m_pMatchesBuffer->Release(); m_pMatchesBuffer = nullptr; }
    if (m_pMatchesStaging) { m_pMatchesStaging->Release(); m_pMatchesStaging = nullptr; }
    if (m_pCounterUAV) { m_pCounterUAV->Release(); m_pCounterUAV = nullptr; }
    if (m_pCounterBuffer) { m_pCounterBuffer->Release(); m_pCounterBuffer = nullptr; }
    if (m_pCounterStaging) { m_pCounterStaging->Release(); m_pCounterStaging = nullptr; }
    m_allocatedSliceSize = 0;
}

bool GpuSearchEngine::AllocateSessionBuffers(size_t sliceSize) {
    if (m_allocatedSliceSize == sliceSize && m_pInputBuffer && m_pMatchesBuffer && m_pCounterBuffer) {
        return true;
    }

    CleanupSessionBuffers();

    // 1. Dynamic Input Buffer (Slice records uploaded per dispatch)
    D3D11_BUFFER_DESC inDesc = {};
    inDesc.ByteWidth = (UINT)(sliceSize * sizeof(GpuTelemetryRecord));
    inDesc.Usage = D3D11_USAGE_DYNAMIC;
    inDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    inDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    inDesc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    inDesc.StructureByteStride = sizeof(GpuTelemetryRecord);

    HRESULT hr = m_pDevice->CreateBuffer(&inDesc, nullptr, &m_pInputBuffer);
    if (FAILED(hr)) return false;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = DXGI_FORMAT_UNKNOWN;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    srvDesc.Buffer.FirstElement = 0;
    srvDesc.Buffer.NumElements = (UINT)sliceSize;

    hr = m_pDevice->CreateShaderResourceView(m_pInputBuffer, &srvDesc, &m_pInputSRV);
    if (FAILED(hr)) return false;

    // 2. Structured Buffer for Matches (uint32_t indices)
    D3D11_BUFFER_DESC matchesDesc = {};
    matchesDesc.ByteWidth = (UINT)(sliceSize * sizeof(uint32_t));
    matchesDesc.Usage = D3D11_USAGE_DEFAULT;
    matchesDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    matchesDesc.CPUAccessFlags = 0;
    matchesDesc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    matchesDesc.StructureByteStride = sizeof(uint32_t);

    hr = m_pDevice->CreateBuffer(&matchesDesc, nullptr, &m_pMatchesBuffer);
    if (FAILED(hr)) return false;

    D3D11_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
    uavDesc.Format = DXGI_FORMAT_UNKNOWN;
    uavDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    uavDesc.Buffer.FirstElement = 0;
    uavDesc.Buffer.NumElements = (UINT)sliceSize;

    hr = m_pDevice->CreateUnorderedAccessView(m_pMatchesBuffer, &uavDesc, &m_pMatchesUAV);
    if (FAILED(hr)) return false;

    // 3. Staging Buffer for Match Indices Readback
    D3D11_BUFFER_DESC stagingDesc = {};
    stagingDesc.ByteWidth = (UINT)(sliceSize * sizeof(uint32_t));
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.BindFlags = 0;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    hr = m_pDevice->CreateBuffer(&stagingDesc, nullptr, &m_pMatchesStaging);
    if (FAILED(hr)) return false;

    // 4. Counter Buffer (1 uint atomic write)
    D3D11_BUFFER_DESC counterDesc = {};
    counterDesc.ByteWidth = 16;
    counterDesc.Usage = D3D11_USAGE_DEFAULT;
    counterDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    counterDesc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    counterDesc.StructureByteStride = sizeof(uint32_t);

    hr = m_pDevice->CreateBuffer(&counterDesc, nullptr, &m_pCounterBuffer);
    if (FAILED(hr)) return false;

    D3D11_UNORDERED_ACCESS_VIEW_DESC countUavDesc = {};
    countUavDesc.Format = DXGI_FORMAT_UNKNOWN;
    countUavDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    countUavDesc.Buffer.FirstElement = 0;
    countUavDesc.Buffer.NumElements = 1;

    hr = m_pDevice->CreateUnorderedAccessView(m_pCounterBuffer, &countUavDesc, &m_pCounterUAV);
    if (FAILED(hr)) return false;

    D3D11_BUFFER_DESC countStagingDesc = {};
    countStagingDesc.ByteWidth = 16;
    countStagingDesc.Usage = D3D11_USAGE_STAGING;
    countStagingDesc.BindFlags = 0;
    countStagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    hr = m_pDevice->CreateBuffer(&countStagingDesc, nullptr, &m_pCounterStaging);
    if (FAILED(hr)) return false;

    m_allocatedSliceSize = sliceSize;
    return true;
}

GpuSearchQuery GpuSearchEngine::ParseQuery(const std::string& raw) {
    GpuSearchQuery q;
    q.rawQuery = raw;

    std::string lower = raw;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return (char)std::tolower(c);
    });

    // Trim whitespace
    while (!lower.empty() && isspace(lower.front())) lower.erase(lower.begin());
    while (!lower.empty() && isspace(lower.back())) lower.pop_back();

    if (lower.empty()) {
        q.matchAll = true;
        return q;
    }

    // 1. Check Core pattern (e.g. "core-04", "core 4", "core34", "core-34")
    size_t corePos = lower.find("core");
    if (corePos != std::string::npos) {
        std::string numPart;
        for (size_t i = corePos + 4; i < lower.size(); ++i) {
            if (isdigit(lower[i])) numPart += lower[i];
            else if (!numPart.empty()) break;
        }
        if (!numPart.empty()) {
            q.hasCoreQuery = 1;
            q.queryCoreId = (uint32_t)std::stoul(numPart);
            return q;
        } else if (lower == "core" || lower == "cor") {
            q.matchAllCores = 1;
            return q;
        }
    }

    // 2. Check Row pattern (e.g. "row-0007618", "row-7618", "row 5")
    size_t rowPos = lower.find("row");
    if (rowPos != std::string::npos) {
        std::string numPart;
        for (size_t i = rowPos + 3; i < lower.size(); ++i) {
            if (isdigit(lower[i])) numPart += lower[i];
            else if (!numPart.empty()) break;
        }
        if (!numPart.empty()) {
            q.hasRowQuery = 1;
            q.queryRowId = (uint32_t)std::stoul(numPart);
            return q;
        } else if (lower == "row") {
            q.matchAllRows = 1;
            return q;
        }
    }

    // 3. Check Zero-Padded Row ID Query (e.g. "0007618", "00123")
    // When a query starts with '0' and has multiple digits without decimal, it is specifically a zero-padded record ID!
    if (lower.find('.') == std::string::npos && lower.size() >= 3 && lower[0] == '0') {
        bool allDigits = true;
        for (char c : lower) { if (!isdigit(c)) { allDigits = false; break; } }
        if (allDigits) {
            try {
                q.hasRowQuery = 1;
                q.queryRowId = (uint32_t)std::stoul(lower);
                return q;
            } catch (...) {}
        }
    }

    // 4. Check Status Keywords (e.g. "active", "peak", "burst", "sync")
    if (lower.find("act") != std::string::npos) q.matchStatusMask |= (1u << 0);
    if (lower.find("peak") != std::string::npos) q.matchStatusMask |= (1u << 1);
    if (lower.find("burst") != std::string::npos) q.matchStatusMask |= (1u << 2);
    if (lower.find("sync") != std::string::npos) q.matchStatusMask |= (1u << 3);
    if (q.matchStatusMask > 0) {
        return q;
    }

    // 5. Check Hex Pattern (e.g. "0x1A2B" or "0x")
    if (lower.rfind("0x", 0) == 0) {
        if (lower.size() > 2) {
            try {
                q.hasHexQuery = 1;
                q.queryHexVal = (uint32_t)std::stoul(lower.substr(2), nullptr, 16);
                q.queryHexMask = 0xFFFFFFFF;
                return q;
            } catch (...) {}
        } else {
            q.matchAll = true;
            return q;
        }
    }

    // 6. Check Floating-Point / Unit Queries (e.g. "3.6 GHz", "3.60", "1.25 V", "45.2 A")
    bool hasDot = (lower.find('.') != std::string::npos);
    bool hasGHz = (lower.find("ghz") != std::string::npos);
    bool hasV   = (lower.find('v') != std::string::npos && lower.find("vec") == std::string::npos);
    bool hasA   = (lower.find('a') != std::string::npos && lower.find("act") == std::string::npos);
    bool hasW   = (lower.find('w') != std::string::npos && lower.find("row") == std::string::npos);
    bool hasC   = (lower.find('c') != std::string::npos && lower.find("core") == std::string::npos && lower.find("sync") == std::string::npos);
    bool hasGB  = (lower.find("gb") != std::string::npos);
    bool hasPS  = (lower.find("ps") != std::string::npos && lower.find("iops") == std::string::npos);
    bool hasDB  = (lower.find("db") != std::string::npos);

    if (hasDot || hasGHz || hasV || hasA || hasW || hasC || hasGB || hasPS || hasDB) {
        // Extract the floating point value and decimal count
        std::string floatStr;
        int decimalPlaces = -1;
        bool seenDot = false;
        for (char c : lower) {
            if (isdigit(c)) {
                floatStr += c;
                if (seenDot) decimalPlaces++;
            } else if (c == '.' && !seenDot) {
                floatStr += c;
                seenDot = true;
                decimalPlaces = 0;
            } else if (!floatStr.empty()) {
                break;
            }
        }

        if (!floatStr.empty()) {
            try {
                float val = std::stof(floatStr);

                // Specific Frequency Search (e.g. "3.6 GHz", "3.60 GHz")
                if (hasGHz) {
                    q.hasFreqQuery = 1;
                    if (decimalPlaces <= 1) {
                        q.queryFreqMin = (uint32_t)std::round(val * 1000.0f);
                        q.queryFreqMax = q.queryFreqMin + (decimalPlaces == 0 ? 999 : 99);
                    } else {
                        q.queryFreqMin = (uint32_t)std::round(val * 1000.0f);
                        q.queryFreqMax = q.queryFreqMin;
                    }
                    return q;
                }

                // Specific Voltage Search (e.g. "1.25 V", "1.250 V")
                if (hasV) {
                    q.hasVoltQuery = 1;
                    if (decimalPlaces < 3) {
                        q.queryVoltMin = (uint32_t)std::round(val * 1000.0f);
                        q.queryVoltMax = q.queryVoltMin + (decimalPlaces == 1 ? 99 : 9);
                    } else {
                        q.queryVoltMin = (uint32_t)std::round(val * 1000.0f);
                        q.queryVoltMax = q.queryVoltMin;
                    }
                    return q;
                }

                // Specific Current Search (e.g. "45.2 A")
                if (hasA) {
                    q.hasCurrQuery = 1;
                    q.queryCurrMin = (uint32_t)std::round(val * 10.0f);
                    q.queryCurrMax = q.queryCurrMin;
                    return q;
                }

                // Specific Unit Metrics
                if (hasW)  { q.hasUnitQuery = 1; q.unitColType = 6; q.unitValMin = q.unitValMax = (uint32_t)val; return q; }
                if (hasC)  { q.hasUnitQuery = 1; q.unitColType = 5; q.unitValMin = q.unitValMax = (uint32_t)val; return q; }
                if (hasGB) { q.hasUnitQuery = 1; q.unitColType = 7; q.unitValMin = q.unitValMax = (uint32_t)val; return q; }
                if (hasPS) { q.hasUnitQuery = 1; q.unitColType = 11; q.unitValMin = q.unitValMax = (uint32_t)val; return q; }
                if (hasDB) { q.hasUnitQuery = 1; q.unitColType = 12; q.unitValMin = q.unitValMax = (uint32_t)std::abs(val); return q; }

                // General Decimal search (e.g. "3.6", "1.25", "45.5") -> matches Frequency, Voltage, Current in proper scale
                if (hasDot) {
                    if (val >= 1.0f && val <= 10.0f) {
                        q.hasFreqQuery = 1;
                        q.queryFreqMin = (uint32_t)std::round(val * 1000.0f);
                        q.queryFreqMax = q.queryFreqMin + (decimalPlaces == 1 ? 99 : 9);

                        q.hasVoltQuery = 1;
                        q.queryVoltMin = (uint32_t)std::round(val * 1000.0f);
                        q.queryVoltMax = q.queryVoltMin + (decimalPlaces == 1 ? 99 : 9);
                    }
                    if (val >= 10.0f && val <= 150.0f) {
                        q.hasCurrQuery = 1;
                        q.queryCurrMin = (uint32_t)std::round(val * 10.0f);
                        q.queryCurrMax = q.queryCurrMin;
                    }
                    return q;
                }
            } catch (...) {}
        }
    }

    // 7. General Integer Numeric Pattern (e.g. "12", "50", "3600", "7618")
    std::string numDigits;
    for (char c : lower) {
        if (isdigit(c)) numDigits += c;
    }
    if (!numDigits.empty() && numDigits.size() <= 9) {
        try {
            q.hasNumericQuery = 1;
            q.queryIntVal = (uint32_t)std::stoul(numDigits);
            q.queryIntDigits = (uint32_t)numDigits.size();
            return q;
        } catch (...) {}
    }

    // 8. Default: match all
    q.matchAll = true;
    return q;
}

bool GpuSearchEngine::StartAsyncSearch(const std::vector<GpuTelemetryRecord>& records,
                                       const std::string& query,
                                       size_t sliceSize) {
    if (!m_isInitialized || records.empty()) return false;

    m_parsedQuery = ParseQuery(query);
    m_pTargetRecords = &records;
    m_asyncTotalRows = records.size();
    m_asyncProcessedRows = 0;
    m_queryText = query;
    m_asyncSliceSize = (std::min)(sliceSize, (size_t)2000000);
    m_cancelRequested = false;
    m_accumulatedMatches.clear();

    if (!AllocateSessionBuffers(m_asyncSliceSize)) {
        return false;
    }

    m_startTime = std::chrono::high_resolution_clock::now();
    m_asyncActive = true;
    return true;
}

bool GpuSearchEngine::StepAsyncSearch(size_t slicesPerStep,
                                      bool& outFinished,
                                      std::vector<uint32_t>& outMatches,
                                      double& outElapsedMs) {
    outFinished = false;
    outElapsedMs = GetElapsedMs();

    if (!m_asyncActive || !m_pTargetRecords) {
        outFinished = true;
        return false;
    }

    if (m_cancelRequested) {
        m_asyncActive = false;
        outFinished = true;
        return false;
    }

    for (size_t s = 0; s < slicesPerStep && m_asyncProcessedRows < m_asyncTotalRows; ++s) {
        if (m_cancelRequested) break;

        size_t currentSliceStart = m_asyncProcessedRows;
        size_t currentSliceCount = (std::min)(m_asyncSliceSize, m_asyncTotalRows - currentSliceStart);

        // 1. Upload Slice via D3D11_MAP_WRITE_DISCARD
        D3D11_MAPPED_SUBRESOURCE mapped = {};
        HRESULT hr = m_pContext->Map(m_pInputBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
        if (FAILED(hr)) {
            m_asyncActive = false;
            outFinished = true;
            return false;
        }
        memcpy(mapped.pData, m_pTargetRecords->data() + currentSliceStart, currentSliceCount * sizeof(GpuTelemetryRecord));
        m_pContext->Unmap(m_pInputBuffer, 0);

        // 2. Update Constant Buffer
        CBufferSearchParamsLayout cb = {};
        cb.g_SliceRecordCount = (uint32_t)currentSliceCount;
        cb.g_SliceBaseRow = (uint32_t)currentSliceStart;
        cb.g_MatchStatusMask = m_parsedQuery.matchStatusMask;
        cb.g_MatchAllCores = m_parsedQuery.matchAllCores;
        cb.g_MatchAllRows = m_parsedQuery.matchAllRows;
        cb.g_HasCoreQuery = m_parsedQuery.hasCoreQuery;
        cb.g_QueryCoreId = m_parsedQuery.queryCoreId;
        cb.g_HasRowQuery = m_parsedQuery.hasRowQuery;
        cb.g_QueryRowId = m_parsedQuery.queryRowId;
        cb.g_HasHexQuery = m_parsedQuery.hasHexQuery;
        cb.g_QueryHexVal = m_parsedQuery.queryHexVal;
        cb.g_QueryHexMask = m_parsedQuery.queryHexMask;

        cb.g_HasFreqQuery = m_parsedQuery.hasFreqQuery;
        cb.g_QueryFreqMin = m_parsedQuery.queryFreqMin;
        cb.g_QueryFreqMax = m_parsedQuery.queryFreqMax;

        cb.g_HasVoltQuery = m_parsedQuery.hasVoltQuery;
        cb.g_QueryVoltMin = m_parsedQuery.queryVoltMin;
        cb.g_QueryVoltMax = m_parsedQuery.queryVoltMax;

        cb.g_HasCurrQuery = m_parsedQuery.hasCurrQuery;
        cb.g_QueryCurrMin = m_parsedQuery.queryCurrMin;
        cb.g_QueryCurrMax = m_parsedQuery.queryCurrMax;

        cb.g_HasUnitQuery = m_parsedQuery.hasUnitQuery;
        cb.g_UnitColType = m_parsedQuery.unitColType;
        cb.g_UnitValMin = m_parsedQuery.unitValMin;
        cb.g_UnitValMax = m_parsedQuery.unitValMax;

        cb.g_HasNumericQuery = m_parsedQuery.hasNumericQuery;
        cb.g_QueryIntVal = m_parsedQuery.queryIntVal;
        cb.g_QueryIntDigits = m_parsedQuery.queryIntDigits;
        cb.g_MatchAll = m_parsedQuery.matchAll ? 1 : 0;

        m_pContext->UpdateSubresource(m_pConstantBuffer, 0, nullptr, &cb, 0, 0);

        // 3. Clear Counter UAV to 0
        UINT zero[4] = {0, 0, 0, 0};
        m_pContext->ClearUnorderedAccessViewUint(m_pCounterUAV, zero);

        // 4. Bind Resources and Dispatch Compute Shader
        m_pContext->CSSetShader(m_pComputeShader, nullptr, 0);
        m_pContext->CSSetConstantBuffers(0, 1, &m_pConstantBuffer);
        m_pContext->CSSetShaderResources(0, 1, &m_pInputSRV);

        ID3D11UnorderedAccessView* uavs[2] = { m_pMatchesUAV, m_pCounterUAV };
        m_pContext->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);

        UINT threadGroups = (UINT)((currentSliceCount + 255) / 256);
        m_pContext->Dispatch(threadGroups, 1, 1);

        // Unbind UAV & SRV
        ID3D11UnorderedAccessView* nullUAVs[2] = { nullptr, nullptr };
        ID3D11ShaderResourceView* nullSRV = nullptr;
        m_pContext->CSSetUnorderedAccessViews(0, 2, nullUAVs, nullptr);
        m_pContext->CSSetShaderResources(0, 1, &nullSRV);

        // 5. Retrieve Match Count from Counter Buffer
        m_pContext->CopyResource(m_pCounterStaging, m_pCounterBuffer);

        uint32_t sliceMatches = 0;
        hr = m_pContext->Map(m_pCounterStaging, 0, D3D11_MAP_READ, 0, &mapped);
        if (SUCCEEDED(hr)) {
            sliceMatches = *(uint32_t*)mapped.pData;
            m_pContext->Unmap(m_pCounterStaging, 0);
        }

        // 6. Read Back Matched Indices
        if (sliceMatches > 0) {
            if (sliceMatches > (uint32_t)currentSliceCount) sliceMatches = (uint32_t)currentSliceCount;
            m_pContext->CopyResource(m_pMatchesStaging, m_pMatchesBuffer);
            hr = m_pContext->Map(m_pMatchesStaging, 0, D3D11_MAP_READ, 0, &mapped);
            if (SUCCEEDED(hr)) {
                const uint32_t* pIndices = (const uint32_t*)mapped.pData;
                m_accumulatedMatches.insert(m_accumulatedMatches.end(), pIndices, pIndices + sliceMatches);
                m_pContext->Unmap(m_pMatchesStaging, 0);
            }
        }

        m_asyncProcessedRows += currentSliceCount;
    }

    if (m_asyncProcessedRows >= m_asyncTotalRows) {
        m_asyncActive = false;
        outFinished = true;
        outMatches = std::move(m_accumulatedMatches);
        outElapsedMs = GetElapsedMs();
    }

    return true;
}

void GpuSearchEngine::CancelAsyncSearch() {
    m_cancelRequested = true;
    m_asyncActive = false;
}

double GpuSearchEngine::GetElapsedMs() const {
    if (!m_asyncActive && m_asyncProcessedRows == 0) return 0.0;
    auto now = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double, std::milli> diff = now - m_startTime;
    return diff.count();
}
