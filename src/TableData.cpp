#include "TableData.h"
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <fstream>
#include <random>
#include <thread>
#include <future>

static inline float ParseFloatFast(const std::string& s);
static float GetGpuRecordFloat(const GpuTelemetryRecord& rec, int col);

static std::string ToLower(const std::string& str) {
    std::string lower = str;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return (char)std::tolower(c);
    });
    return lower;
}

void DataTable::ApplyFilter() {
    filteredRowIndices.clear();
    std::string query = ToLower(searchFilter);
    size_t totalCount = isGpuBacked ? gpuRecords.size() : rows.size();

    if (query.empty()) {
        isFilteredOrSorted = false;
        filteredRowIndices.shrink_to_fit();
        return;
    }

    isFilteredOrSorted = true;
    
    // Fast parallel CPU search for tables <= 500K rows
    const unsigned int hwThreads = (std::max)(1u, (unsigned int)std::thread::hardware_concurrency());
    const size_t chunkSize = (totalCount + hwThreads - 1) / hwThreads;

    std::vector<std::vector<uint32_t>> localMatches(hwThreads);
    std::vector<std::future<void>> searchFutures;

    for (unsigned int t = 0; t < hwThreads; ++t) {
        size_t start = t * chunkSize;
        size_t end = (std::min)(start + chunkSize, totalCount);
        if (start >= end) continue;

        searchFutures.push_back(std::async(std::launch::async, [&, t, start, end]() {
            auto& matches = localMatches[t];
            matches.reserve((end - start) / 4);

            if (!isGpuBacked) {
                for (size_t i = start; i < end; ++i) {
                    bool matched = false;
                    for (const auto& cell : rows[i].cells) {
                        if (ToLower(cell).find(query) != std::string::npos) {
                            matched = true;
                            break;
                        }
                    }
                    if (matched) matches.push_back((uint32_t)i);
                }
            } else {
                char buf[64];
                for (size_t i = start; i < end; ++i) {
                    bool matched = false;
                    for (int c = 0; c < (int)columns.size(); ++c) {
                        GetCellText(i, c, buf, sizeof(buf));
                        if (ToLower(buf).find(query) != std::string::npos) {
                            matched = true;
                            break;
                        }
                    }
                    if (matched) matches.push_back((uint32_t)i);
                }
            }
        }));
    }

    for (auto& f : searchFutures) {
        f.get();
    }

    size_t totalMatches = 0;
    for (const auto& lm : localMatches) totalMatches += lm.size();
    filteredRowIndices.reserve(totalMatches);
    for (const auto& lm : localMatches) {
        filteredRowIndices.insert(filteredRowIndices.end(), lm.begin(), lm.end());
    }
}

void DataTable::Sort(int colIndex, bool ascending) {
    if (colIndex < 0 || colIndex >= (int)columns.size()) return;

    sortColumn = colIndex;
    sortAscending = ascending;
    ColumnType type = columns[colIndex].type;

    size_t total = GetRowCount();
    if (!isFilteredOrSorted || filteredRowIndices.size() != total) {
        filteredRowIndices.resize(total);
        for (size_t i = 0; i < total; ++i) {
            filteredRowIndices[i] = (uint32_t)i;
        }
    }
    isFilteredOrSorted = true;

    char bufA[64];
    char bufB[64];

    if (isGpuBacked) {
        std::sort(filteredRowIndices.begin(), filteredRowIndices.end(), [&](size_t a, size_t b) {
            if (a >= gpuRecords.size() || b >= gpuRecords.size()) return false;
            const auto& recA = gpuRecords[a];
            const auto& recB = gpuRecords[b];

            if (type == ColumnType::Number || type == ColumnType::Currency || type == ColumnType::Percentage) {
                float valA = GetGpuRecordFloat(recA, colIndex);
                float valB = GetGpuRecordFloat(recB, colIndex);
                return ascending ? (valA < valB) : (valA > valB);
            } else {
                GetCellText(a, colIndex, bufA, sizeof(bufA));
                GetCellText(b, colIndex, bufB, sizeof(bufB));
                int cmp = strcmp(bufA, bufB);
                return ascending ? (cmp < 0) : (cmp > 0);
            }
        });
    } else {
        std::sort(filteredRowIndices.begin(), filteredRowIndices.end(), [&](size_t a, size_t b) {
            const std::string& valA = (a < rows.size() && colIndex < (int)rows[a].cells.size()) ? rows[a].cells[colIndex] : "";
            const std::string& valB = (b < rows.size() && colIndex < (int)rows[b].cells.size()) ? rows[b].cells[colIndex] : "";

            if (type == ColumnType::Number || type == ColumnType::Currency || type == ColumnType::Percentage) {
                float numA = ParseFloatFast(valA);
                float numB = ParseFloatFast(valB);
                return ascending ? (numA < numB) : (numA > numB);
            } else {
                int cmp = valA.compare(valB);
                return ascending ? (cmp < 0) : (cmp > 0);
            }
        });
    }
}

void DataTable::SetFilteredIndices(std::vector<uint32_t>&& indices, int colIndex, bool ascending) {
    filteredRowIndices = std::move(indices);
    isFilteredOrSorted = true;
    sortColumn = colIndex;
    sortAscending = ascending;
}

void DataTable::SetFilteredIndices(const std::vector<uint32_t>& indices, int colIndex, bool ascending) {
    filteredRowIndices = indices;
    isFilteredOrSorted = true;
    sortColumn = colIndex;
    sortAscending = ascending;
}

void DataTable::ClearSelection() {
    for (auto& row : rows) {
        row.isSelected = false;
    }
}

void DataTable::SelectAll() {
    for (size_t idx : filteredRowIndices) {
        rows[idx].isSelected = true;
    }
}

void DataTable::SetLiveSnapshot(const std::vector<std::vector<std::string>>& snapshot, float currentTime) {
    rows.clear();
    rows.reserve(snapshot.size());
    for (const auto& cells : snapshot) {
        TableRow row;
        row.cells = cells;
        row.lastMutationTime = currentTime;
        rows.push_back(row);
    }
    ApplyFilter();
    if (sortColumn >= 0) {
        Sort(sortColumn, sortAscending);
    }
}

void DataTable::ApplyDelta(size_t rowIndex, const std::vector<std::string>& cells, float currentTime) {
    if (rowIndex >= rows.size()) return;
    rows[rowIndex].cells = cells;
    rows[rowIndex].lastMutationTime = currentTime;
}

static inline float ParseFloatFast(const std::string& s) {
    if (s.empty()) return 0.0f;
    const char* p = s.c_str();
    while (*p && !isdigit((unsigned char)*p) && *p != '-' && *p != '.') p++;
    if (!*p) return 0.0f;
    char* endPtr = nullptr;
    return strtof(p, &endPtr);
}

std::vector<int> DataTable::GetNumericColumnIndices() const {
    std::vector<int> indices;
    for (size_t c = 0; c < columns.size(); ++c) {
        if (columns[c].type == ColumnType::Number ||
            columns[c].type == ColumnType::Currency ||
            columns[c].type == ColumnType::Percentage) {
            indices.push_back((int)c);
        }
    }
    // If none marked numeric, test first few rows
    if (indices.empty() && !rows.empty()) {
        for (size_t c = 0; c < columns.size(); ++c) {
            indices.push_back((int)c);
        }
    }
    return indices;
}

void DataTable::GetCellText(size_t rowIdx, int colIdx, char* outBuf, size_t bufSize) const {
    if (!isGpuBacked) {
        if (rowIdx < rows.size() && colIdx < (int)rows[rowIdx].cells.size()) {
            strncpy_s(outBuf, bufSize, rows[rowIdx].cells[colIdx].c_str(), _TRUNCATE);
        } else {
            outBuf[0] = '\0';
        }
        return;
    }

    if (rowIdx >= gpuRecords.size()) {
        outBuf[0] = '\0';
        return;
    }

    const auto& rec = gpuRecords[rowIdx];
    static const char* statusNames[] = { "Active", "Peak", "Burst", "Sync" };

    switch (colIdx) {
    case 0: snprintf(outBuf, bufSize, "ROW-%07u", rec.recordId); break;
    case 1: snprintf(outBuf, bufSize, "CORE-%02u", (unsigned int)rec.coreId); break;
    case 2: snprintf(outBuf, bufSize, "%.3f V", rec.voltage_mv / 1000.0f); break;
    case 3: snprintf(outBuf, bufSize, "%.1f A", rec.current_da / 10.0f); break;
    case 4: snprintf(outBuf, bufSize, "%.2f GHz", rec.freq_mhz / 1000.0f); break;
    case 5: snprintf(outBuf, bufSize, "%u C", (unsigned int)rec.temp_c); break;
    case 6: snprintf(outBuf, bufSize, "%u W", (unsigned int)rec.power_w); break;
    case 7: snprintf(outBuf, bufSize, "%u GB/s", (unsigned int)rec.bw_gbps); break;
    case 8: snprintf(outBuf, bufSize, "%u k", (unsigned int)rec.iops_k); break;
    case 9: snprintf(outBuf, bufSize, "%u M/s", (unsigned int)rec.vec_ops_m); break;
    case 10: snprintf(outBuf, bufSize, "%u k", (unsigned int)rec.miss_k); break;
    case 11: snprintf(outBuf, bufSize, "%u ps", (unsigned int)rec.jitter_ps); break;
    case 12: snprintf(outBuf, bufSize, "%d dB", (int)rec.noise_db); break;
    case 13: strncpy_s(outBuf, bufSize, statusNames[rec.status % 4], _TRUNCATE); break;
    case 14: snprintf(outBuf, bufSize, "%02u:%02u:%02u.000", (rec.time_sec / 3600) % 24, (rec.time_sec / 60) % 60, rec.time_sec % 60); break;
    case 15: snprintf(outBuf, bufSize, "0x%08X", rec.crc32); break;
    default: outBuf[0] = '\0'; break;
    }
}

static float GetGpuRecordFloat(const GpuTelemetryRecord& rec, int col) {
    switch (col) {
    case 0: return (float)rec.recordId;
    case 1: return (float)rec.coreId;
    case 2: return rec.voltage_mv / 1000.0f;
    case 3: return rec.current_da / 10.0f;
    case 4: return rec.freq_mhz / 1000.0f;
    case 5: return (float)rec.temp_c;
    case 6: return (float)rec.power_w;
    case 7: return (float)rec.bw_gbps;
    case 8: return (float)rec.iops_k;
    case 9: return (float)rec.vec_ops_m;
    case 10: return (float)rec.miss_k;
    case 11: return (float)rec.jitter_ps;
    case 12: return (float)rec.noise_db;
    case 14: return (float)rec.time_sec;
    case 15: return (float)rec.crc32;
    default: return 0.0f;
    }
}

void DataTable::Extract2DPoints(int colX, int colY,
                                std::vector<DataPoint2D>& outPoints,
                                float& minX, float& maxX,
                                float& minY, float& maxY) const
{
    outPoints.clear();
    size_t total = GetRowCount();
    if (total == 0 || colY < 0) return;

    minX = 1e9f; maxX = -1e9f;
    minY = 1e9f; maxY = -1e9f;

    size_t maxExtract = 500000;
    size_t stride = (total > maxExtract) ? (total / maxExtract) : 1;
    outPoints.reserve(total / stride + 1);

    if (isGpuBacked) {
        char labelBuf[32];
        for (size_t i = 0; i < total; i += stride) {
            size_t idx = GetRowIndex(i);
            if (idx >= gpuRecords.size()) continue;
            const auto& rec = gpuRecords[idx];

            float x = (colX < 0) ? (float)i : GetGpuRecordFloat(rec, colX);
            float y = GetGpuRecordFloat(rec, colY);

            if (x < minX) minX = x; if (x > maxX) maxX = x;
            if (y < minY) minY = y; if (y > maxY) maxY = y;

            DataPoint2D pt;
            pt.x = x;
            pt.y = y;
            snprintf(labelBuf, sizeof(labelBuf), "#%07u", rec.recordId);
            pt.label = labelBuf;
            outPoints.push_back(pt);
        }
    } else {
        for (size_t i = 0; i < total; i += stride) {
            size_t idx = GetRowIndex(i);
            if (idx >= rows.size()) continue;
            const auto& row = rows[idx];
            if (colY >= (int)row.cells.size()) continue;

            float x = (colX < 0 || colX >= (int)row.cells.size()) ? (float)i : ParseFloatFast(row.cells[colX]);
            float y = ParseFloatFast(row.cells[colY]);

            if (x < minX) minX = x; if (x > maxX) maxX = x;
            if (y < minY) minY = y; if (y > maxY) maxY = y;

            DataPoint2D pt;
            pt.x = x;
            pt.y = y;
            pt.label = row.cells.empty() ? ("#" + std::to_string(i)) : row.cells[0];
            outPoints.push_back(pt);
        }
    }

    if (minX > maxX) { minX = 0.0f; maxX = 1.0f; }
    if (minY > maxY) { minY = 0.0f; maxY = 1.0f; }
}

void DataTable::Extract3DPoints(int colX, int colY, int colZ,
                                std::vector<DataPoint3D>& outPoints,
                                float& minX, float& maxX,
                                float& minY, float& maxY,
                                float& minZ, float& maxZ) const
{
    outPoints.clear();
    size_t total = GetRowCount();
    if (total == 0 || colX < 0 || colY < 0 || colZ < 0) return;

    minX = 1e9f; maxX = -1e9f;
    minY = 1e9f; maxY = -1e9f;
    minZ = 1e9f; maxZ = -1e9f;

    size_t maxDisplayPoints = 25000;
    size_t stride = (total > maxDisplayPoints) ? (total / maxDisplayPoints) : 1;
    outPoints.reserve(total / stride + 1);

    if (isGpuBacked) {
        char labelBuf[32];
        for (size_t i = 0; i < total; i += stride) {
            size_t idx = GetRowIndex(i);
            if (idx >= gpuRecords.size()) continue;
            const auto& rec = gpuRecords[idx];

            float x = GetGpuRecordFloat(rec, colX);
            float y = GetGpuRecordFloat(rec, colY);
            float z = GetGpuRecordFloat(rec, colZ);

            if (x < minX) minX = x; if (x > maxX) maxX = x;
            if (y < minY) minY = y; if (y > maxY) maxY = y;
            if (z < minZ) minZ = z; if (z > maxZ) maxZ = z;

            DataPoint3D pt;
            pt.x = x;
            pt.y = y;
            pt.z = z;
            snprintf(labelBuf, sizeof(labelBuf), "ROW-%07u", rec.recordId);
            pt.label = labelBuf;
            outPoints.push_back(pt);
        }
    } else {
        for (size_t i = 0; i < total; i += stride) {
            size_t idx = GetRowIndex(i);
            if (idx >= rows.size()) continue;
            const auto& row = rows[idx];
            if (colX >= (int)row.cells.size() || colY >= (int)row.cells.size() || colZ >= (int)row.cells.size())
                continue;

            float x = ParseFloatFast(row.cells[colX]);
            float y = ParseFloatFast(row.cells[colY]);
            float z = ParseFloatFast(row.cells[colZ]);

            if (x < minX) minX = x; if (x > maxX) maxX = x;
            if (y < minY) minY = y; if (y > maxY) maxY = y;
            if (z < minZ) minZ = z; if (z > maxZ) maxZ = z;

            DataPoint3D pt;
            pt.x = x;
            pt.y = y;
            pt.z = z;
            pt.label = row.cells.empty() ? "" : row.cells[0];
            outPoints.push_back(pt);
        }
    }

    if (minX > maxX) { minX = 0.0f; maxX = 1.0f; }
    if (minY > maxY) { minY = 0.0f; maxY = 1.0f; }
    if (minZ > maxZ) { minZ = 0.0f; maxZ = 1.0f; }
}

TableManager::TableManager() {
    InitializeSampleData();
}

std::shared_ptr<DataTable> TableManager::EnsureLiveTable() {
    for (auto& t : m_tables) {
        if (t->id == "live_socket_db") {
            return t;
        }
    }

    auto liveTable = std::make_shared<DataTable>();
    liveTable->id = "live_socket_db";
    liveTable->name = "[LIVE] Global High-Frequency Exchange";
    liveTable->category = "Socket DB";
    liveTable->description = "Live TCP stream from 1500-row in-memory database engine with rapid price/order mutations.";
    liveTable->isLiveStreaming = true;

    liveTable->columns = {
        { "Symbol", ColumnType::String, 110.0f },
        { "Last Price", ColumnType::Currency, 110.0f },
        { "24h Change", ColumnType::Percentage, 100.0f },
        { "Bid", ColumnType::Currency, 100.0f },
        { "Ask", ColumnType::Currency, 100.0f },
        { "Spread", ColumnType::Currency, 90.0f },
        { "Volume 24h", ColumnType::Number, 110.0f },
        { "Trades/Sec", ColumnType::Number, 100.0f },
        { "Order Depth", ColumnType::Number, 100.0f },
        { "VWAP", ColumnType::Currency, 100.0f },
        { "High 24h", ColumnType::Currency, 100.0f },
        { "Low 24h", ColumnType::Currency, 100.0f },
        { "Latency (us)", ColumnType::Number, 100.0f },
        { "Engine Status", ColumnType::Status, 110.0f },
        { "Match Time", ColumnType::String, 120.0f },
        { "Match ID", ColumnType::String, 120.0f }
    };

    m_tables.insert(m_tables.begin(), liveTable); // Place at top of repository
    m_activeIndex = 0;
    return liveTable;
}

void TableManager::InitializeSampleData() {
    m_tables.clear();

    std::mt19937 rng(42);

    // ==========================================
    // Table 1: Financial Transactions (20 cols, 1000 rows)
    // ==========================================
    {
        auto table = std::make_shared<DataTable>();
        table->id = "transactions";
        table->name = "Global Financial Ledger";
        table->category = "Finance";
        table->description = "Real-time cross-border settlements, authorizations, and fee breakdowns.";
        table->columns = {
            { "Txn ID", ColumnType::String, 110.0f },
            { "Timestamp", ColumnType::String, 150.0f },
            { "Customer Name", ColumnType::String, 160.0f },
            { "Email", ColumnType::String, 210.0f },
            { "Country", ColumnType::String, 90.0f },
            { "Currency", ColumnType::String, 80.0f },
            { "Gross Amount", ColumnType::Currency, 120.0f },
            { "Tax", ColumnType::Currency, 90.0f },
            { "Processing Fee", ColumnType::Currency, 110.0f },
            { "Net Payout", ColumnType::Currency, 120.0f },
            { "Payment Method", ColumnType::String, 130.0f },
            { "Card Brand", ColumnType::String, 110.0f },
            { "Last 4 Digits", ColumnType::String, 100.0f },
            { "Status", ColumnType::Status, 110.0f },
            { "Risk Score", ColumnType::Number, 100.0f },
            { "IP Address", ColumnType::String, 130.0f },
            { "Device OS", ColumnType::String, 110.0f },
            { "Merchant Account", ColumnType::String, 150.0f },
            { "Settlement Date", ColumnType::String, 130.0f },
            { "Auth Code", ColumnType::String, 110.0f }
        };

        const char* firstNames[] = { "James", "Emma", "Liam", "Olivia", "Noah", "Ava", "William", "Sophia", "Lucas", "Isabella", "Alex", "Chloe", "Benjamin", "Mia", "Ethan" };
        const char* lastNames[] = { "Smith", "Johnson", "Williams", "Brown", "Jones", "Garcia", "Miller", "Davis", "Rodriguez", "Martinez", "Hernandez", "Lopez", "Gonzalez" };
        const char* countries[] = { "USA", "GBR", "DEU", "FRA", "JPN", "CAN", "AUS", "SGP", "NLD", "CHE", "BRA", "IND" };
        const char* currencies[] = { "USD", "EUR", "GBP", "JPY", "AUD", "CAD", "SGD", "CHF" };
        const char* methods[] = { "Credit Card", "Apple Pay", "Google Pay", "SEPA Transfer", "Wire Transfer", "PayPal" };
        const char* brands[] = { "Visa", "Mastercard", "Amex", "Discover", "JCB" };
        const char* statuses[] = { "Settled", "Settled", "Settled", "Pending", "Authorized", "Refunded", "Declined" };
        const char* devices[] = { "Windows 11", "macOS Sonoma", "iOS 17", "Android 14", "Linux x86" };

        for (int i = 1; i <= 1000; ++i) {
            TableRow row;
            std::string fname = firstNames[rng() % 15];
            std::string lname = lastNames[rng() % 13];
            std::string name = fname + " " + lname;
            std::string email = ToLower(fname) + "." + ToLower(lname) + "@example.com";
            std::string country = countries[rng() % 12];
            std::string currency = currencies[rng() % 8];
            
            double gross = (rng() % 100000) / 10.0 + 15.0;
            double tax = gross * 0.0825;
            double fee = gross * 0.029 + 0.30;
            double net = gross - tax - fee;

            std::ostringstream ssGross, ssTax, ssFee, ssNet;
            ssGross << "$" << std::fixed << std::setprecision(2) << gross;
            ssTax << "$" << std::fixed << std::setprecision(2) << tax;
            ssFee << "$" << std::fixed << std::setprecision(2) << fee;
            ssNet << "$" << std::fixed << std::setprecision(2) << net;

            int risk = rng() % 100;
            int last4 = 1000 + (rng() % 9000);
            
            std::ostringstream ssTxn, ssTime, ssIp, ssAuth;
            ssTxn << "TXN-" << std::setw(6) << std::setfill('0') << i;
            ssTime << "2026-08-" << (10 + (i % 4)) << " " << std::setw(2) << std::setfill('0') << (rng() % 24) << ":" 
                   << std::setw(2) << std::setfill('0') << (rng() % 60) << ":" << std::setw(2) << std::setfill('0') << (rng() % 60);
            ssIp << (100 + (rng() % 100)) << "." << (rng() % 255) << "." << (rng() % 255) << "." << (1 + (rng() % 254));
            ssAuth << "AUTH" << (100000 + (rng() % 900000));

            row.cells = {
                ssTxn.str(),
                ssTime.str(),
                name,
                email,
                country,
                currency,
                ssGross.str(),
                ssTax.str(),
                ssFee.str(),
                ssNet.str(),
                methods[rng() % 6],
                brands[rng() % 5],
                std::to_string(last4),
                statuses[rng() % 7],
                std::to_string(risk),
                ssIp.str(),
                devices[rng() % 5],
                "MERCH-00" + std::to_string(10 + (rng() % 8)),
                "2026-08-" + std::to_string(14 + (i % 3)),
                ssAuth.str()
            };
            table->rows.push_back(row);
        }
        table->ApplyFilter();
        m_tables.push_back(table);
    }

    // ==========================================
    // Table 2: Employee Master Directory (16 cols, 500 rows)
    // ==========================================
    {
        auto table = std::make_shared<DataTable>();
        table->id = "employees";
        table->name = "Staff & Personnel Master";
        table->category = "Human Resources";
        table->description = "Comprehensive employee directory with job positions, department, and compensation.";
        table->columns = {
            { "Emp ID", ColumnType::String, 100.0f },
            { "Full Name", ColumnType::String, 160.0f },
            { "Job Title", ColumnType::String, 180.0f },
            { "Department", ColumnType::String, 140.0f },
            { "Office Location", ColumnType::String, 140.0f },
            { "Work Email", ColumnType::String, 210.0f },
            { "Phone Ext", ColumnType::String, 100.0f },
            { "Hire Date", ColumnType::String, 120.0f },
            { "Annual Salary", ColumnType::Currency, 130.0f },
            { "Target Bonus", ColumnType::Percentage, 110.0f },
            { "Performance", ColumnType::String, 110.0f },
            { "Direct Manager", ColumnType::String, 160.0f },
            { "Project Code", ColumnType::String, 120.0f },
            { "Work Mode", ColumnType::String, 110.0f },
            { "Clearance Level", ColumnType::String, 120.0f },
            { "Status", ColumnType::Status, 100.0f }
        };

        const char* titles[] = { "Principal Software Engineer", "Senior Graphics Engineer", "DirectX Technical Lead", "DevOps Architect", "Product Designer", "Data Scientist", "Security Engineer", "HR Director", "VP of Engineering", "Solutions Specialist" };
        const char* departments[] = { "Core Graphics", "Engine Architecture", "Platform Infrastructure", "Product Design", "Security & Cloud", "Operations", "Executive Staff" };
        const char* offices[] = { "San Francisco HQ", "Seattle Tech Hub", "Austin Campus", "London Core", "Tokyo Office", "Remote - US", "Remote - Global" };
        const char* workModes[] = { "Hybrid (3/2)", "Full Remote", "Onsite 100%", "Flexible" };
        const char* ratings[] = { "Exceeds Expectations", "Exceptional", "Meets Expectations", "Top Performer", "Strong Contributor" };
        const char* clearances[] = { "Level 4 (Executive)", "Level 3 (Secret)", "Level 2 (Confidential)", "Level 1 (Standard)" };

        for (int i = 1; i <= 500; ++i) {
            TableRow row;
            std::ostringstream ssId, ssSal, ssBonus, ssPhone, ssDate;
            ssId << "EMP-" << std::setw(5) << std::setfill('0') << i;
            
            double salary = 85000.0 + (rng() % 160) * 1000.0;
            int bonus = 10 + (rng() % 25);
            ssSal << "$" << std::fixed << std::setprecision(0) << salary;
            ssBonus << bonus << "%";
            ssPhone << "x" << (1000 + (rng() % 9000));
            ssDate << (2018 + (rng() % 8)) << "-" << std::setw(2) << std::setfill('0') << (1 + (rng() % 12)) << "-" << std::setw(2) << std::setfill('0') << (1 + (rng() % 28));

            row.cells = {
                ssId.str(),
                "Staff Member #" + std::to_string(i),
                titles[rng() % 10],
                departments[rng() % 7],
                offices[rng() % 7],
                "staff." + std::to_string(i) + "@acmecorp.internal",
                ssPhone.str(),
                ssDate.str(),
                ssSal.str(),
                ssBonus.str(),
                ratings[rng() % 5],
                "Director " + std::to_string(1 + (i % 12)),
                "PRJ-" + std::to_string(101 + (rng() % 20)),
                workModes[rng() % 4],
                clearances[rng() % 4],
                (i % 19 == 0) ? "On Leave" : "Active"
            };
            table->rows.push_back(row);
        }
        table->ApplyFilter();
        m_tables.push_back(table);
    }

    // ==========================================
    // Table 3: Product Inventory & Warehouse (18 cols, 400 rows)
    // ==========================================
    {
        auto table = std::make_shared<DataTable>();
        table->id = "inventory";
        table->name = "Global Warehouse Inventory";
        table->category = "Logistics";
        table->description = "SKU level physical stock counts, bin locations, wholesale cost, and reorder levels.";
        table->columns = {
            { "SKU Code", ColumnType::String, 120.0f },
            { "Product Description", ColumnType::String, 220.0f },
            { "Category", ColumnType::String, 140.0f },
            { "Brand", ColumnType::String, 130.0f },
            { "Unit Cost", ColumnType::Currency, 110.0f },
            { "MSRP Retail", ColumnType::Currency, 110.0f },
            { "Gross Margin", ColumnType::Percentage, 110.0f },
            { "Warehouse Facility", ColumnType::String, 150.0f },
            { "Aisle", ColumnType::String, 80.0f },
            { "Shelf Bin", ColumnType::String, 90.0f },
            { "In Stock", ColumnType::Number, 100.0f },
            { "Allocated", ColumnType::Number, 100.0f },
            { "Available", ColumnType::Number, 100.0f },
            { "Reorder Point", ColumnType::Number, 110.0f },
            { "Primary Supplier", ColumnType::String, 160.0f },
            { "Lead Time (Days)", ColumnType::Number, 120.0f },
            { "Weight (kg)", ColumnType::Number, 100.0f },
            { "Stock Health", ColumnType::Status, 110.0f }
        };

        const char* prodCats[] = { "Displays & Panels", "Graphics Cards", "Processors", "DDR5 Memory", "NVMe Storage", "Power Supplies", "Cooling & Radiators", "Motherboards" };
        const char* brands[] = { "TitanTek", "ApexForce", "HyperDrive", "VortexLab", "NovaChip", "AeroCool", "Zenith" };
        const char* warehouses[] = { "North America WH-1", "North America WH-2", "Europe Central (Frankfurt)", "Asia Pacific (Singapore)", "UK Distribution Center" };
        const char* suppliers[] = { "OmniSilicon Global", "Quantum Component Ltd", "Pacific Micro Supply", "EuroTech Foundry", "Apex Industrial Co" };

        for (int i = 1; i <= 400; ++i) {
            TableRow row;
            std::ostringstream ssSku, ssCost, ssMsrp, ssMargin, ssWeight;
            ssSku << "SKU-" << (100000 + i);

            double cost = 20.0 + (rng() % 950) * 1.5;
            double msrp = cost * (1.3 + (rng() % 50) * 0.01);
            double margin = ((msrp - cost) / msrp) * 100.0;
            double weight = 0.2 + (rng() % 150) * 0.1;

            ssCost << "$" << std::fixed << std::setprecision(2) << cost;
            ssMsrp << "$" << std::fixed << std::setprecision(2) << msrp;
            ssMargin << std::fixed << std::setprecision(1) << margin << "%";
            ssWeight << std::fixed << std::setprecision(2) << weight;

            int inStock = 50 + (rng() % 2500);
            int allocated = rng() % (inStock / 2 + 1);
            int available = inStock - allocated;
            int reorder = 100 + (rng() % 300);

            std::string health = (available < reorder) ? "Low Stock" : (available > 2000 ? "Overstocked" : "Healthy");

            row.cells = {
                ssSku.str(),
                "Component " + std::string(brands[rng() % 7]) + " Series-" + std::to_string(100 + (i % 50)),
                prodCats[rng() % 8],
                brands[rng() % 7],
                ssCost.str(),
                ssMsrp.str(),
                ssMargin.str(),
                warehouses[rng() % 5],
                "A-" + std::to_string(1 + (rng() % 30)),
                "B-" + std::to_string(1 + (rng() % 99)),
                std::to_string(inStock),
                std::to_string(allocated),
                std::to_string(available),
                std::to_string(reorder),
                suppliers[rng() % 5],
                std::to_string(3 + (rng() % 25)),
                ssWeight.str(),
                health
            };
            table->rows.push_back(row);
        }
        table->ApplyFilter();
        m_tables.push_back(table);
    }

    // ==========================================
    // Table 4: Server Cluster Telemetry (14 cols, 250 rows)
    // ==========================================
    {
        auto table = std::make_shared<DataTable>();
        table->id = "telemetry";
        table->name = "Server Cluster Telemetry";
        table->category = "Infrastructure";
        table->description = "Live metrics for distributed cluster instances, CPU, memory, and network throughput.";
        table->columns = {
            { "Host Node", ColumnType::String, 130.0f },
            { "Cluster Region", ColumnType::String, 130.0f },
            { "Rack ID", ColumnType::String, 90.0f },
            { "Instance Tier", ColumnType::String, 120.0f },
            { "CPU Usage", ColumnType::Percentage, 100.0f },
            { "Memory (GB)", ColumnType::String, 110.0f },
            { "Mem Utilization", ColumnType::Percentage, 120.0f },
            { "Disk IOPS", ColumnType::Number, 100.0f },
            { "Net In (MB/s)", ColumnType::Number, 110.0f },
            { "Net Out (MB/s)", ColumnType::Number, 110.0f },
            { "GPU Temp (C)", ColumnType::Number, 110.0f },
            { "Uptime (Days)", ColumnType::Number, 110.0f },
            { "K8s Pods", ColumnType::Number, 90.0f },
            { "Health Status", ColumnType::Status, 110.0f }
        };

        const char* regions[] = { "us-east-1 (N. Virginia)", "us-west-2 (Oregon)", "eu-west-1 (Ireland)", "ap-southeast-1 (Singapore)", "ap-northeast-1 (Tokyo)" };
        const char* tiers[] = { "gpu.h100.8x", "c6i.16xlarge", "m6i.32xlarge", "r6i.16xlarge", "p4de.24xlarge" };

        for (int i = 1; i <= 250; ++i) {
            TableRow row;
            std::ostringstream ssNode, ssCpu, ssMem, ssMemPct, ssGpu;
            ssNode << "node-" << std::setw(4) << std::setfill('0') << i << ".internal";
            
            int cpu = 15 + (rng() % 82);
            int memTotal = 256;
            int memUsed = 40 + (rng() % 200);
            int memPct = (memUsed * 100) / memTotal;
            int gpuTemp = 38 + (rng() % 45);

            ssCpu << cpu << "%";
            ssMem << memUsed << " / " << memTotal << " GB";
            ssMemPct << memPct << "%";
            ssGpu << gpuTemp << " C";

            std::string health = (cpu > 90 || memPct > 90 || gpuTemp > 80) ? "Degraded" : ((rng() % 40 == 0) ? "Maintenance" : "Healthy");

            row.cells = {
                ssNode.str(),
                regions[rng() % 5],
                "RACK-" + std::to_string(10 + (i % 20)),
                tiers[rng() % 5],
                ssCpu.str(),
                ssMem.str(),
                ssMemPct.str(),
                std::to_string(1500 + (rng() % 45000)),
                std::to_string(50 + (rng() % 950)),
                std::to_string(80 + (rng() % 1200)),
                ssGpu.str(),
                std::to_string(1 + (rng() % 365)),
                std::to_string(8 + (rng() % 48)),
                health
            };
            table->rows.push_back(row);
        }
        table->ApplyFilter();
        m_tables.push_back(table);
    }
}

void TableManager::AddCustomTable(const std::string& name, int cols, int rowsCount) {
    auto table = std::make_shared<DataTable>();
    table->id = "custom_" + std::to_string(m_tables.size() + 1);
    table->name = name.empty() ? ("Custom Matrix (" + std::to_string(cols) + "x" + std::to_string(rowsCount) + ")") : name;
    table->category = "Generated";
    table->description = "Procedurally generated table matrix with " + std::to_string(cols) + " columns and " + std::to_string(rowsCount) + " rows.";

    for (int c = 1; c <= cols; ++c) {
        TableColumn col;
        col.name = "Column " + std::to_string(c);
        col.type = (c % 4 == 0) ? ColumnType::Currency : ((c % 4 == 1) ? ColumnType::String : ColumnType::Number);
        col.defaultWidth = 120.0f;
        table->columns.push_back(col);
    }

    for (int r = 1; r <= rowsCount; ++r) {
        TableRow row;
        for (int c = 1; c <= cols; ++c) {
            if (c == 1) {
                row.cells.push_back("ROW-" + std::to_string(r));
            } else if (c % 4 == 0) {
                std::ostringstream ss;
                ss << "$" << std::fixed << std::setprecision(2) << (r * 12.5 + c * 3.75);
                row.cells.push_back(ss.str());
            } else if (c % 4 == 1) {
                row.cells.push_back("Data " + std::to_string(r) + ":" + std::to_string(c));
            } else {
                row.cells.push_back(std::to_string((r * 17 + c * 31) % 9999));
            }
        }
        table->rows.push_back(row);
    }

    table->ApplyFilter();
    m_tables.push_back(table);
    m_activeIndex = (int)m_tables.size() - 1;
}

std::shared_ptr<DataTable> TableManager::AddOneMillionStressTestTable() {
    auto table = std::make_shared<DataTable>();
    table->id = "stress_1m";
    table->name = "⚡ [1,000,000 ROWS] GPU Hardware Telemetry Matrix";
    table->category = "Stress Test";
    table->description = "Extreme stress benchmark containing 1,000,000 rows across 16 high-density telemetry channels.";

    table->columns = {
        { "Record ID", ColumnType::String, 130.0f },
        { "Core Channel", ColumnType::String, 110.0f },
        { "Voltage (V)", ColumnType::Number, 100.0f },
        { "Current (A)", ColumnType::Number, 100.0f },
        { "Frequency (GHz)", ColumnType::Number, 120.0f },
        { "Core Temp (C)", ColumnType::Number, 110.0f },
        { "Power (W)", ColumnType::Number, 100.0f },
        { "Bandwidth (GB/s)", ColumnType::Number, 130.0f },
        { "IOPS (k)", ColumnType::Number, 100.0f },
        { "Vector Ops (M/s)", ColumnType::Number, 120.0f },
        { "Cache Misses (k)", ColumnType::Number, 120.0f },
        { "Jitter (ps)", ColumnType::Number, 100.0f },
        { "Signal Noise (dB)", ColumnType::Number, 120.0f },
        { "Status", ColumnType::Status, 110.0f },
        { "Timestamp (us)", ColumnType::String, 140.0f },
        { "CRC32 Checksum", ColumnType::String, 130.0f }
    };

    const int totalRows = 1000000;
    table->rows.resize(totalRows);

    const char* statuses[] = { "Active", "Active", "Peak", "Active", "Burst", "Sync" };

    char bufId[32];
    char bufCore[16];
    char bufVolt[16];
    char bufCurr[16];
    char bufFreq[16];
    char bufTemp[16];
    char bufPwr[16];
    char bufBw[16];
    char bufIops[16];
    char bufVec[16];
    char bufMiss[16];
    char bufJit[16];
    char bufNoise[16];
    char bufTime[32];
    char bufCrc[16];

    for (int r = 0; r < totalRows; ++r) {
        int core = 1 + (r % 64);
        int v_int = 1100 + ((r * 7) % 300);
        int curr = 15 + ((r * 13) % 95);
        int freq = 3600 + ((r * 17) % 2200);
        int temp = 42 + ((r * 23) % 48);
        int pwr = 65 + ((r * 31) % 210);
        int bw = 400 + ((r * 11) % 900);
        int iops = 800 + ((r * 19) % 3200);
        int vecOps = 2000 + ((r * 29) % 8000);
        int miss = 5 + ((r * 37) % 85);
        int jitter = 4 + ((r * 41) % 28);
        int noise = -92 + ((r * 43) % 35);

        snprintf(bufId, sizeof(bufId), "ROW-%07d", r + 1);
        snprintf(bufCore, sizeof(bufCore), "CORE-%02d", core);
        snprintf(bufVolt, sizeof(bufVolt), "%.3f V", v_int / 1000.0f);
        snprintf(bufCurr, sizeof(bufCurr), "%d.2 A", curr);
        snprintf(bufFreq, sizeof(bufFreq), "%.2f GHz", freq / 1000.0f);
        snprintf(bufTemp, sizeof(bufTemp), "%d C", temp);
        snprintf(bufPwr, sizeof(bufPwr), "%d W", pwr);
        snprintf(bufBw, sizeof(bufBw), "%d GB/s", bw);
        snprintf(bufIops, sizeof(bufIops), "%d k", iops);
        snprintf(bufVec, sizeof(bufVec), "%d M/s", vecOps);
        snprintf(bufMiss, sizeof(bufMiss), "%d k", miss);
        snprintf(bufJit, sizeof(bufJit), "%d ps", jitter);
        snprintf(bufNoise, sizeof(bufNoise), "%d dB", noise);
        snprintf(bufTime, sizeof(bufTime), "%02d:%02d:%02d.%06d", (r / 3600000) % 24, (r / 60000) % 60, (r / 1000) % 60, (r % 1000) * 1000);
        snprintf(bufCrc, sizeof(bufCrc), "0x%08X", (unsigned int)(r * 2654435761u));

        auto& row = table->rows[r];
        row.cells = {
            bufId, bufCore, bufVolt, bufCurr, bufFreq, bufTemp, bufPwr, bufBw,
            bufIops, bufVec, bufMiss, bufJit, bufNoise, statuses[r % 6], bufTime, bufCrc
        };
    }

    table->ApplyFilter();
    m_tables.push_back(table);
    m_activeIndex = (int)m_tables.size() - 1;
    return table;
}

void DataTable::SetGpuDataset(std::vector<GpuTelemetryRecord>&& records, const std::string& tableName) {
    isGpuBacked = true;
    gpuRecords = std::move(records);
    name = tableName.empty() ? ("GPU Matrix (" + std::to_string(gpuRecords.size()) + " Records)") : tableName;
    category = "GPU Compute";
    description = "Hardware-generated DirectX 11 HLSL Compute Shader matrix with " + std::to_string(gpuRecords.size()) + " rows in VRAM.";

    columns = {
        { "Record ID", ColumnType::String, 130.0f },
        { "Core Channel", ColumnType::String, 110.0f },
        { "Voltage (V)", ColumnType::Number, 100.0f },
        { "Current (A)", ColumnType::Number, 100.0f },
        { "Frequency (GHz)", ColumnType::Number, 120.0f },
        { "Core Temp (C)", ColumnType::Number, 110.0f },
        { "Power (W)", ColumnType::Number, 100.0f },
        { "Bandwidth (GB/s)", ColumnType::Number, 130.0f },
        { "IOPS (k)", ColumnType::Number, 100.0f },
        { "Vector Ops (M/s)", ColumnType::Number, 120.0f },
        { "Cache Misses (k)", ColumnType::Number, 120.0f },
        { "Jitter (ps)", ColumnType::Number, 100.0f },
        { "Signal Noise (dB)", ColumnType::Number, 120.0f },
        { "Status", ColumnType::Status, 110.0f },
        { "Timestamp (s)", ColumnType::String, 130.0f },
        { "CRC32 Checksum", ColumnType::String, 130.0f }
    };

    sortColumn = -1;
    sortAscending = true;
    isFilteredOrSorted = false;
    filteredRowIndices.clear();
    ApplyFilter();
}

std::shared_ptr<DataTable> TableManager::AddGpuComputeTable(std::vector<GpuTelemetryRecord>&& records, const std::string& name, bool replaceExisting) {
    if (replaceExisting) {
        // Free previously created large GPU datasets to keep RAM bounded to only 1 active dataset!
        for (auto it = m_tables.begin(); it != m_tables.end(); ) {
            if ((*it)->isGpuBacked && (*it)->gpuRecords.size() >= 5000000) {
                (*it)->gpuRecords.clear();
                (*it)->gpuRecords.shrink_to_fit();
                (*it)->filteredRowIndices.clear();
                (*it)->filteredRowIndices.shrink_to_fit();
                it = m_tables.erase(it);
            } else {
                ++it;
            }
        }
    }

    auto table = std::make_shared<DataTable>();
    table->id = "gpu_table_" + std::to_string(m_tables.size() + 1);
    table->SetGpuDataset(std::move(records), name);

    m_tables.push_back(table);
    m_activeIndex = (int)m_tables.size() - 1;
    return table;
}

void TableManager::RemoveTable(int idx) {
    if (idx >= 0 && idx < (int)m_tables.size()) {
        auto& t = m_tables[idx];
        t->gpuRecords.clear();
        t->gpuRecords.shrink_to_fit();
        t->rows.clear();
        t->rows.shrink_to_fit();
        t->filteredRowIndices.clear();
        t->filteredRowIndices.shrink_to_fit();

        m_tables.erase(m_tables.begin() + idx);
        if (m_activeIndex >= (int)m_tables.size()) {
            m_activeIndex = (int)m_tables.size() - 1;
        }
    }
}

void TableManager::PurgeOldGpuTables() {
    for (auto it = m_tables.begin(); it != m_tables.end(); ) {
        if ((*it)->isGpuBacked && (*it)->gpuRecords.size() >= 5000000) {
            (*it)->gpuRecords.clear();
            (*it)->gpuRecords.shrink_to_fit();
            (*it)->filteredRowIndices.clear();
            (*it)->filteredRowIndices.shrink_to_fit();
            it = m_tables.erase(it);
        } else {
            ++it;
        }
    }
    if (m_activeIndex >= (int)m_tables.size()) {
        m_activeIndex = (int)m_tables.size() - 1;
    }
}

static std::vector<std::string> ParseCsvLine(const std::string& line) {
    std::vector<std::string> cells;
    std::string cell;
    bool inQuotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (c == '\"') {
            if (inQuotes && i + 1 < line.size() && line[i + 1] == '\"') {
                cell += '\"';
                i++; // Skip escaped quote
            } else {
                inQuotes = !inQuotes;
            }
        } else if (c == ',' && !inQuotes) {
            // Trim whitespace
            size_t start = cell.find_first_not_of(" \t\r\n");
            size_t end = cell.find_last_not_of(" \t\r\n");
            cells.push_back((start == std::string::npos) ? "" : cell.substr(start, end - start + 1));
            cell.clear();
        } else {
            cell += c;
        }
    }
    size_t start = cell.find_first_not_of(" \t\r\n");
    size_t end = cell.find_last_not_of(" \t\r\n");
    cells.push_back((start == std::string::npos) ? "" : cell.substr(start, end - start + 1));
    return cells;
}

std::shared_ptr<DataTable> TableManager::LoadTableFromCSV(const std::string& filepath, std::string& outError) {
    std::ifstream file(filepath);
    if (!file.is_open()) {
        outError = "Could not open file: " + filepath;
        return nullptr;
    }

    std::string line;
    // Skip empty lines at top
    while (std::getline(file, line)) {
        if (!line.empty() && line.find_first_not_of(" \t\r\n") != std::string::npos) break;
    }

    if (line.empty()) {
        outError = "CSV file is empty";
        return nullptr;
    }

    // Strip UTF-8 BOM if present
    if (line.size() >= 3 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF) {
        line = line.substr(3);
    }

    std::vector<std::string> headers = ParseCsvLine(line);
    if (headers.empty()) {
        outError = "No column headers detected in CSV";
        return nullptr;
    }

    auto table = std::make_shared<DataTable>();
    
    // Extract filename from filepath
    std::string filename = filepath;
    size_t lastSlash = filename.find_last_of("\\/");
    if (lastSlash != std::string::npos) {
        filename = filename.substr(lastSlash + 1);
    }
    
    table->id = "csv_" + std::to_string(m_tables.size() + 1);
    table->name = filename;
    table->category = "CSV IMPORT";
    table->description = "Imported from " + filepath;
    table->isGpuBacked = false;

    for (size_t c = 0; c < headers.size(); ++c) {
        TableColumn col;
        col.name = headers[c].empty() ? ("Col_" + std::to_string(c)) : headers[c];
        col.type = ColumnType::String;
        col.defaultWidth = 140.0f;
        col.visible = true;
        table->columns.push_back(col);
    }

    // Read all rows
    size_t expectedCols = headers.size();
    table->rows.reserve(10000);

    while (std::getline(file, line)) {
        if (line.empty() || line.find_first_not_of(" \t\r\n") == std::string::npos) continue;
        auto cells = ParseCsvLine(line);
        while (cells.size() < expectedCols) cells.push_back("");
        if (cells.size() > expectedCols) cells.resize(expectedCols);

        TableRow row;
        row.cells = std::move(cells);
        row.isSelected = false;
        row.lastMutationTime = 0.0f;
        table->rows.push_back(std::move(row));
    }
    file.close();

    // Infer Column Types
    size_t sampleCount = (std::min)((size_t)100, table->rows.size());
    for (size_t c = 0; c < table->columns.size(); ++c) {
        int numCount = 0;
        int currCount = 0;
        int pctCount = 0;
        int totalNonEmpty = 0;

        for (size_t r = 0; r < sampleCount; ++r) {
            const std::string& val = table->rows[r].cells[c];
            if (val.empty()) continue;
            totalNonEmpty++;

            if (val.front() == '$') currCount++;
            else if (val.back() == '%') pctCount++;
            else {
                char* endPtr = nullptr;
                strtod(val.c_str(), &endPtr);
                if (endPtr != val.c_str() && (*endPtr == '\0' || *endPtr == ' ' || *endPtr == 'f')) {
                    numCount++;
                }
            }
        }

        if (totalNonEmpty > 0) {
            if (currCount >= totalNonEmpty / 2) table->columns[c].type = ColumnType::Currency;
            else if (pctCount >= totalNonEmpty / 2) table->columns[c].type = ColumnType::Percentage;
            else if (numCount >= totalNonEmpty / 2) table->columns[c].type = ColumnType::Number;
        }
    }

    table->filteredRowIndices.clear();
    table->ApplyFilter();

    m_tables.push_back(table);
    m_activeIndex = (int)m_tables.size() - 1;
    return table;
}

