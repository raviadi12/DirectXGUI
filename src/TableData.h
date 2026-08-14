#pragma once
#include <string>
#include <vector>
#include <memory>
#include <functional>
#include "GpuDataGen.h"

enum class ColumnType {
    String,
    Number,
    Currency,
    Percentage,
    Status
};

struct TableColumn {
    std::string name;
    ColumnType type = ColumnType::String;
    float defaultWidth = 130.0f;
    bool visible = true;
};

struct TableRow {
    std::vector<std::string> cells;
    bool isSelected = false;
    float lastMutationTime = 0.0f; // Visual flash timer
};

struct DataPoint2D {
    float x = 0.0f;
    float y = 0.0f;
    std::string label;
};

struct DataPoint3D {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    std::string label;
};

class DataTable {
public:
    std::string id;
    std::string name;
    std::string category;
    std::string description;
    std::vector<TableColumn> columns;
    std::vector<TableRow> rows;

    bool isLiveStreaming = false;
    bool isGpuBacked = false;
    std::vector<GpuTelemetryRecord> gpuRecords;

    // Filtered row indices cache for search/filtering
    bool isFilteredOrSorted = false;
    std::vector<uint32_t> filteredRowIndices;
    std::string searchFilter;
    int sortColumn = -1;
    bool sortAscending = true;

    inline size_t GetRowCount() const {
        return isFilteredOrSorted ? filteredRowIndices.size() : (isGpuBacked ? gpuRecords.size() : rows.size());
    }

    inline size_t GetRowIndex(size_t visualIndex) const {
        return isFilteredOrSorted ? filteredRowIndices[visualIndex] : visualIndex;
    }

    // Pinned column
    bool pinFirstColumn = false;

    void ApplyFilter();
    void Sort(int colIndex, bool ascending);
    void SetFilteredIndices(std::vector<uint32_t>&& indices, int colIndex, bool ascending);
    void SetFilteredIndices(const std::vector<uint32_t>& indices, int colIndex, bool ascending);
    void ClearSelection();
    void SelectAll();

    void SetLiveSnapshot(const std::vector<std::vector<std::string>>& snapshot, float currentTime);
    void ApplyDelta(size_t rowIndex, const std::vector<std::string>& cells, float currentTime);
    void SetGpuDataset(std::vector<GpuTelemetryRecord>&& records, const std::string& name);

    void GetCellText(size_t rowIdx, int colIdx, char* outBuf, size_t bufSize) const;

    std::vector<int> GetNumericColumnIndices() const;
    void Extract2DPoints(int colX, int colY,
                         std::vector<DataPoint2D>& outPoints,
                         float& minX, float& maxX,
                         float& minY, float& maxY) const;
    void Extract3DPoints(int colX, int colY, int colZ,
                         std::vector<DataPoint3D>& outPoints,
                         float& minX, float& maxX,
                         float& minY, float& maxY,
                         float& minZ, float& maxZ) const;
};

class TableManager {
public:
    TableManager();
    void InitializeSampleData();

    std::vector<std::shared_ptr<DataTable>>& GetTables() { return m_tables; }
    std::shared_ptr<DataTable> GetActiveTable() {
        if (m_activeIndex >= 0 && m_activeIndex < (int)m_tables.size()) {
            return m_tables[m_activeIndex];
        }
        return nullptr;
    }
    int GetActiveIndex() const { return m_activeIndex; }
    void SetActiveIndex(int idx) {
        if (idx >= 0 && idx < (int)m_tables.size()) {
            m_activeIndex = idx;
        }
    }

    void AddCustomTable(const std::string& name, int cols, int rows);
    std::shared_ptr<DataTable> EnsureLiveTable();
    std::shared_ptr<DataTable> AddOneMillionStressTestTable();
    std::shared_ptr<DataTable> AddGpuComputeTable(std::vector<GpuTelemetryRecord>&& records, const std::string& name, bool replaceExisting = true);
    std::shared_ptr<DataTable> LoadTableFromCSV(const std::string& filepath, std::string& outError);
    void RemoveTable(int idx);
    void PurgeOldGpuTables();

private:
    std::vector<std::shared_ptr<DataTable>> m_tables;
    int m_activeIndex = 0;
};
