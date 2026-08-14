#pragma once
#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <thread>
#include <chrono>
#include <mutex>
#include <cstdint>

class DataTable;

#pragma pack(push, 4)
struct NumericSortItem {
    uint32_t sortKey;   // 32-bit mapped float/uint key for linear Radix Sort
    uint32_t rowIndex;  // row index in source table
};
#pragma pack(pop)
static_assert(sizeof(NumericSortItem) == 8, "NumericSortItem must be exactly 8 bytes for <6GB RAM safety");

struct StringSortItem {
    uint64_t prefix64;  // 8-byte ASCII prefix packed into uint64_t for O(1) comparison
    uint32_t rowIndex;
};

class AsyncSortEngine {
public:
    AsyncSortEngine();
    ~AsyncSortEngine();

    bool StartSort(std::shared_ptr<DataTable> table, int columnIndex, bool ascending);
    void Cancel();
    
    bool IsRunning() const { return m_isRunning.load(); }
    bool IsCompleted() const { return m_isCompleted.load(); }
    bool WasCancelled() const { return m_wasCancelled.load(); }

    float GetProgress() const { return m_progress.load(); }
    std::string GetStageName() const;
    std::string GetColumnName() const;
    int GetColumnIndex() const { return m_columnIndex; }
    bool GetAscending() const { return m_ascending; }
    size_t GetTotalRows() const { return m_totalRows; }
    double GetElapsedSeconds() const;
    double GetRowsPerSecond() const;

    bool TakeResult(std::vector<uint32_t>& outIndices);

private:
    void WorkerRoutine(std::shared_ptr<DataTable> table, int columnIndex, bool ascending);
    void SortNumericRadix(std::shared_ptr<DataTable> table, int columnIndex, bool ascending, size_t totalCount);
    void SortStringParallel(std::shared_ptr<DataTable> table, int columnIndex, bool ascending, size_t totalCount);

    std::atomic<bool> m_isRunning{false};
    std::atomic<bool> m_isCompleted{false};
    std::atomic<bool> m_cancelRequested{false};
    std::atomic<bool> m_wasCancelled{false};
    std::atomic<float> m_progress{0.0f};

    int m_columnIndex = 0;
    bool m_ascending = true;
    size_t m_totalRows = 0;
    std::string m_columnName = "";
    std::string m_stageName = "Idle";

    std::chrono::high_resolution_clock::time_point m_startTime;
    double m_finalElapsedSeconds = 0.0;

    std::thread m_workerThread;
    mutable std::mutex m_stateMutex;
    std::vector<uint32_t> m_resultIndices;
};
