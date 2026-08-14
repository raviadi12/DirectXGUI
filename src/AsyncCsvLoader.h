#pragma once
#include <d3d11.h>
#include <d3dcompiler.h>
#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <thread>
#include <chrono>
#include "TableData.h"

class AsyncCsvLoader {
public:
    AsyncCsvLoader();
    ~AsyncCsvLoader();

    bool Initialize(ID3D11Device* device, ID3D11DeviceContext* context);
    void Release();

    bool Start(const std::string& filepath);
    void Cancel();

    bool IsRunning() const { return m_isRunning.load(); }
    bool IsCompleted() const { return m_isCompleted.load(); }
    bool WasCancelled() const { return m_wasCancelled.load(); }
    bool IsGpuAccelerated() const { return m_isGpuAccelerated.load(); }

    float GetProgress() const;
    std::string GetStageName() const;
    const std::string& GetFilename() const { return m_filename; }
    const std::string& GetFilepath() const { return m_filepath; }
    const std::string& GetError() const { return m_errorMessage; }

    uint64_t GetTotalBytes() const { return m_totalBytes.load(); }
    uint64_t GetProcessedBytes() const { return m_processedBytes.load(); }
    uint64_t GetParsedRowCount() const { return m_parsedRowCount.load(); }
    double GetElapsedSeconds() const;
    double GetThroughputMBs() const;
    int GetThreadCount() const { return m_threadCount; }

    std::shared_ptr<DataTable> TakeResult();

private:
    void WorkerThread();
    bool CreateGpuShaders();

    ID3D11Device* m_pDevice = nullptr;
    ID3D11DeviceContext* m_pContext = nullptr;
    ID3D11ComputeShader* m_pScanComputeShader = nullptr;
    ID3D11Buffer* m_pConstantBuffer = nullptr;
    bool m_isGpuInitialized = false;

    std::string m_filepath;
    std::string m_filename;
    std::string m_errorMessage;

    std::atomic<bool> m_isRunning{ false };
    std::atomic<bool> m_isCompleted{ false };
    std::atomic<bool> m_wasCancelled{ false };
    std::atomic<bool> m_cancelRequested{ false };
    std::atomic<bool> m_isGpuAccelerated{ true };

    std::atomic<uint64_t> m_totalBytes{ 0 };
    std::atomic<uint64_t> m_processedBytes{ 0 };
    std::atomic<uint64_t> m_parsedRowCount{ 0 };
    std::atomic<int> m_stage{ 0 }; // 0: Reading, 1: GPU Scanning, 2: Parallel Parsing, 3: Assembling & Type Infer

    int m_threadCount = 1;
    std::chrono::high_resolution_clock::time_point m_startTime;
    std::unique_ptr<std::thread> m_pThread;
    std::shared_ptr<DataTable> m_pLoadedTable;
};
