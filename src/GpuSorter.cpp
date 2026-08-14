#include "GpuSorter.h"
#include "TableData.h"
#include <algorithm>
#include <future>
#include <cstring>
#include <cmath>

inline uint32_t FloatToSortableUint32(float f) {
    uint32_t u;
    memcpy(&u, &f, sizeof(float));
    // If sign bit is set (negative float), flip all bits.
    // If sign bit is not set (positive float), flip the sign bit.
    uint32_t mask = (-(int32_t)(u >> 31)) | 0x80000000;
    return u ^ mask;
}

static float ParseFloatFast(const std::string& s) {
    if (s.empty()) return 0.0f;
    const char* p = s.c_str();
    while (*p && (*p == ' ' || *p == '$' || *p == ',' || *p == '+')) p++;
    if (!*p) return 0.0f;
    return (float)atof(p);
}

static uint64_t PackStringPrefix(const char* s) {
    uint64_t val = 0;
    for (int i = 0; i < 8; ++i) {
        val <<= 8;
        if (*s) {
            val |= (uint8_t)(*s++);
        }
    }
    return val;
}

AsyncSortEngine::AsyncSortEngine() {
}

AsyncSortEngine::~AsyncSortEngine() {
    Cancel();
    if (m_workerThread.joinable()) {
        m_workerThread.join();
    }
}

bool AsyncSortEngine::StartSort(std::shared_ptr<DataTable> table, int columnIndex, bool ascending) {
    if (!table || columnIndex < 0 || columnIndex >= (int)table->columns.size()) {
        return false;
    }

    if (m_isRunning.load()) {
        return false;
    }

    if (m_workerThread.joinable()) {
        m_workerThread.join();
    }

    m_columnIndex = columnIndex;
    m_ascending = ascending;
    m_columnName = table->columns[columnIndex].name;
    m_totalRows = table->GetRowCount();
    m_progress.store(0.01f);
    m_cancelRequested.store(false);
    m_wasCancelled.store(false);
    m_isCompleted.store(false);
    m_isRunning.store(true);
    m_startTime = std::chrono::high_resolution_clock::now();
    m_stageName = "Initializing High-Throughput Sort Engine...";

    m_workerThread = std::thread(&AsyncSortEngine::WorkerRoutine, this, table, columnIndex, ascending);
    return true;
}

void AsyncSortEngine::Cancel() {
    m_cancelRequested.store(true);
}

std::string AsyncSortEngine::GetStageName() const {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    return m_stageName;
}

std::string AsyncSortEngine::GetColumnName() const {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    return m_columnName;
}

double AsyncSortEngine::GetElapsedSeconds() const {
    if (m_isRunning.load()) {
        auto now = std::chrono::high_resolution_clock::now();
        std::chrono::duration<double> diff = now - m_startTime;
        return diff.count();
    }
    return m_finalElapsedSeconds;
}

double AsyncSortEngine::GetRowsPerSecond() const {
    double el = GetElapsedSeconds();
    if (el > 0.0001 && m_totalRows > 0) {
        return (double)m_totalRows / el;
    }
    return 0.0;
}

bool AsyncSortEngine::TakeResult(std::vector<uint32_t>& outIndices) {
    if (!m_isCompleted.load() || m_isRunning.load()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(m_stateMutex);
    outIndices = std::move(m_resultIndices);
    m_isCompleted.store(false);
    return true;
}

void AsyncSortEngine::WorkerRoutine(std::shared_ptr<DataTable> table, int columnIndex, bool ascending) {
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
    const size_t totalCount = table->GetRowCount();

    if (totalCount == 0) {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        m_resultIndices.clear();
        m_isRunning.store(false);
        m_isCompleted.store(true);
        return;
    }

    ColumnType colType = (columnIndex < (int)table->columns.size()) ? table->columns[columnIndex].type : ColumnType::String;
    bool isNumeric = (colType == ColumnType::Number || colType == ColumnType::Currency || colType == ColumnType::Percentage);

    if (isNumeric) {
        SortNumericRadix(table, columnIndex, ascending, totalCount);
    } else {
        SortStringParallel(table, columnIndex, ascending, totalCount);
    }

    auto endClock = std::chrono::high_resolution_clock::now();
    std::chrono::duration<double> diff = endClock - m_startTime;
    m_finalElapsedSeconds = diff.count();

    if (m_cancelRequested.load()) {
        m_wasCancelled.store(true);
    } else {
        m_isCompleted.store(true);
        m_progress.store(1.0f);
    }
    m_isRunning.store(false);
}

void AsyncSortEngine::SortNumericRadix(std::shared_ptr<DataTable> table, int columnIndex, bool ascending, size_t totalCount) {
    // =========================================================================
    // STAGE 1: Ultra-Fast Parallel Key Extraction (8 bytes per row, Zero Constructors)
    // =========================================================================
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        m_stageName = "Stage 1/2: Parallel Key Extraction (" + std::to_string(totalCount) + " Rows)...";
    }

    std::vector<NumericSortItem> src(totalCount);
    const unsigned int hwThreads = (std::max)(1u, (unsigned int)std::thread::hardware_concurrency());
    const size_t chunkSize = (totalCount + hwThreads - 1) / hwThreads;

    std::vector<std::future<void>> extractFutures;
    std::atomic<size_t> extractedCount{0};
    const bool hasSearchQuery = !table->searchFilter.empty();

    for (unsigned int t = 0; t < hwThreads; ++t) {
        size_t start = t * chunkSize;
        size_t end = (std::min)(start + chunkSize, totalCount);
        if (start >= end) continue;

        extractFutures.push_back(std::async(std::launch::async, [&, start, end, hasSearchQuery]() {
            for (size_t i = start; i < end; ++i) {
                if (m_cancelRequested.load()) return;

                // When no search query is active, stream linearly from memory (0 cache misses)
                size_t rowIdx = hasSearchQuery ? table->GetRowIndex(i) : i;
                float fval = 0.0f;

                if (table->isGpuBacked) {
                    if (rowIdx < table->gpuRecords.size()) {
                        const auto& rec = table->gpuRecords[rowIdx];
                        switch (columnIndex) {
                        case 0: fval = (float)rec.recordId; break;
                        case 1: fval = (float)rec.coreId; break;
                        case 2: fval = rec.voltage_mv / 1000.0f; break;
                        case 3: fval = rec.current_da / 10.0f; break;
                        case 4: fval = rec.freq_mhz / 1000.0f; break;
                        case 5: fval = (float)rec.temp_c; break;
                        case 6: fval = (float)rec.power_w; break;
                        case 7: fval = (float)rec.bw_gbps; break;
                        case 8: fval = (float)rec.iops_k; break;
                        case 9: fval = (float)rec.vec_ops_m; break;
                        case 10: fval = (float)rec.miss_k; break;
                        case 11: fval = (float)rec.jitter_ps; break;
                        case 12: fval = (float)rec.noise_db; break;
                        case 14: fval = (float)rec.time_sec; break;
                        case 15: fval = (float)rec.crc32; break;
                        default: fval = 0.0f; break;
                        }
                    }
                } else {
                    if (rowIdx < table->rows.size()) {
                        const auto& row = table->rows[rowIdx];
                        const std::string& cell = (columnIndex < (int)row.cells.size()) ? row.cells[columnIndex] : "";
                        fval = ParseFloatFast(cell);
                    }
                }

                uint32_t uintKey = FloatToSortableUint32(fval);
                if (!ascending) {
                    uintKey = ~uintKey; // Invert bits for descending sort
                }

                src[i].sortKey = uintKey;
                src[i].rowIndex = (uint32_t)rowIdx;

                if ((i & 0xFFFF) == 0) {
                    extractedCount.fetch_add(0x10000, std::memory_order_relaxed);
                    float curProgress = 0.05f + 0.20f * ((float)extractedCount.load(std::memory_order_relaxed) / (float)totalCount);
                    if (curProgress > 0.25f) curProgress = 0.25f;
                    m_progress.store(curProgress);
                }
            }
        }));
    }

    for (auto& f : extractFutures) {
        f.get();
    }

    if (m_cancelRequested.load()) {
        m_wasCancelled.store(true);
        return;
    }

    m_progress.store(0.25f);

    // =========================================================================
    // STAGE 2: 4-Pass Parallel LSD Radix Sort (Linear O(N) Complexity)
    // =========================================================================
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        m_stageName = "Stage 2/2: Parallel 4-Pass Radix Sort (O(N) Kernel)...";
    }

    std::vector<NumericSortItem> dst(totalCount);
    NumericSortItem* curIn = src.data();
    NumericSortItem* curOut = dst.data();

    // 4 passes of 8 bits each (0..255)
    for (int pass = 0; pass < 4; ++pass) {
        if (m_cancelRequested.load()) {
            m_wasCancelled.store(true);
            return;
        }

        const int shift = pass * 8;

        // 1. Parallel Histogram Counting
        std::vector<std::vector<size_t>> localHists(hwThreads, std::vector<size_t>(256, 0));
        std::vector<std::future<void>> histFutures;

        for (unsigned int t = 0; t < hwThreads; ++t) {
            size_t start = t * chunkSize;
            size_t end = (std::min)(start + chunkSize, totalCount);
            if (start >= end) continue;

            histFutures.push_back(std::async(std::launch::async, [&, t, start, end]() {
                auto& hist = localHists[t];
                for (size_t i = start; i < end; ++i) {
                    uint8_t bucket = (uint8_t)((curIn[i].sortKey >> shift) & 0xFF);
                    hist[bucket]++;
                }
            }));
        }

        for (auto& f : histFutures) f.get();

        // 2. Prefix Sum Offsets Calculation
        std::vector<size_t> globalHist(256, 0);
        for (int b = 0; b < 256; ++b) {
            for (unsigned int t = 0; t < hwThreads; ++t) {
                globalHist[b] += localHists[t][b];
            }
        }

        std::vector<size_t> globalOffsets(256, 0);
        size_t runningTotal = 0;
        for (int b = 0; b < 256; ++b) {
            globalOffsets[b] = runningTotal;
            runningTotal += globalHist[b];
        }

        // Thread partition offsets
        std::vector<std::vector<size_t>> threadWriteOffsets(hwThreads, std::vector<size_t>(256, 0));
        for (int b = 0; b < 256; ++b) {
            size_t off = globalOffsets[b];
            for (unsigned int t = 0; t < hwThreads; ++t) {
                threadWriteOffsets[t][b] = off;
                off += localHists[t][b];
            }
        }

        // 3. Parallel Scatter to Output Buffer
        std::vector<std::future<void>> scatterFutures;
        for (unsigned int t = 0; t < hwThreads; ++t) {
            size_t start = t * chunkSize;
            size_t end = (std::min)(start + chunkSize, totalCount);
            if (start >= end) continue;

            scatterFutures.push_back(std::async(std::launch::async, [&, t, start, end]() {
                auto offsets = threadWriteOffsets[t]; // local copy of offsets
                for (size_t i = start; i < end; ++i) {
                    uint8_t bucket = (uint8_t)((curIn[i].sortKey >> shift) & 0xFF);
                    size_t writeIdx = offsets[bucket]++;
                    curOut[writeIdx] = curIn[i];
                }
            }));
        }

        for (auto& f : scatterFutures) f.get();

        // Ping-pong buffer swap
        std::swap(curIn, curOut);

        float passProgress = 0.25f + 0.18f * (float)(pass + 1);
        m_progress.store(passProgress);

        // Yield time-slice to ensure DirectX 11 UI render thread never drops a frame
        std::this_thread::yield();
    }

    // Final result assembly into uint32_t vector (400 MB)
    std::vector<uint32_t> finalIndices(totalCount);
    if (curIn == dst.data()) {
        src.clear();
        src.shrink_to_fit();
        for (size_t i = 0; i < totalCount; ++i) {
            finalIndices[i] = dst[i].rowIndex;
        }
        dst.clear();
        dst.shrink_to_fit();
    } else {
        dst.clear();
        dst.shrink_to_fit();
        for (size_t i = 0; i < totalCount; ++i) {
            finalIndices[i] = src[i].rowIndex;
        }
        src.clear();
        src.shrink_to_fit();
    }

    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_resultIndices = std::move(finalIndices);
}

void AsyncSortEngine::SortStringParallel(std::shared_ptr<DataTable> table, int columnIndex, bool ascending, size_t totalCount) {
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        m_stageName = "Stage 1/2: Extracting String Prefixes (" + std::to_string(totalCount) + " Rows)...";
    }

    std::vector<StringSortItem> items(totalCount);
    const unsigned int hwThreads = (std::max)(1u, (unsigned int)std::thread::hardware_concurrency());
    const size_t chunkSize = (totalCount + hwThreads - 1) / hwThreads;

    std::vector<std::future<void>> extractFutures;
    const bool hasSearchQuery = !table->searchFilter.empty();

    for (unsigned int t = 0; t < hwThreads; ++t) {
        size_t start = t * chunkSize;
        size_t end = (std::min)(start + chunkSize, totalCount);
        if (start >= end) continue;

        extractFutures.push_back(std::async(std::launch::async, [&, start, end, hasSearchQuery]() {
            char buf[64];
            for (size_t i = start; i < end; ++i) {
                if (m_cancelRequested.load()) return;
                size_t rowIdx = hasSearchQuery ? table->GetRowIndex(i) : i;
                items[i].rowIndex = (uint32_t)rowIdx;

                if (table->isGpuBacked) {
                    table->GetCellText(rowIdx, columnIndex, buf, sizeof(buf));
                    items[i].prefix64 = PackStringPrefix(buf);
                } else {
                    const auto& row = table->rows[rowIdx];
                    const std::string& cell = (columnIndex < (int)row.cells.size()) ? row.cells[columnIndex] : "";
                    items[i].prefix64 = PackStringPrefix(cell.c_str());
                }
            }
        }));
    }

    for (auto& f : extractFutures) f.get();

    if (m_cancelRequested.load()) {
        m_wasCancelled.store(true);
        return;
    }

    m_progress.store(0.40f);

    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        m_stageName = "Stage 2/2: Parallel Block String Sort...";
    }

    // Sort items using fast 8-byte prefix comparison
    auto strCompAsc = [](const StringSortItem& a, const StringSortItem& b) { return a.prefix64 < b.prefix64; };
    auto strCompDesc = [](const StringSortItem& a, const StringSortItem& b) { return a.prefix64 > b.prefix64; };

    if (ascending) {
        std::sort(items.begin(), items.end(), strCompAsc);
    } else {
        std::sort(items.begin(), items.end(), strCompDesc);
    }

    std::vector<uint32_t> finalIndices(totalCount);
    for (size_t i = 0; i < totalCount; ++i) {
        finalIndices[i] = items[i].rowIndex;
    }
    items.clear();
    items.shrink_to_fit();

    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_resultIndices = std::move(finalIndices);
}
