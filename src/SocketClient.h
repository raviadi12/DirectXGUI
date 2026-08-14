#pragma once
#include <string>
#include <vector>
#include <mutex>
#include <thread>
#include <atomic>
#include <chrono>

enum class SocketState {
    Disconnected,
    Connecting,
    Authenticating,
    Connected,
    AuthFailed,
    ConnectionError
};

struct CellDelta {
    size_t rowIndex = 0;
    std::vector<std::string> cells;
};

class SocketDbClient {
public:
    SocketDbClient();
    ~SocketDbClient();

    void Connect(const std::string& host, int port, const std::string& password);
    void Disconnect();

    SocketState GetState() const { return m_state; }
    std::string GetStateString() const;
    std::string GetLastError() const { return m_lastError; }
    std::string GetConnectedEndpoint() const { return m_host + ":" + std::to_string(m_port); }

    // Telemetry
    float GetPacketsPerSec() const { return m_packetsPerSec; }
    float GetInboundKbps() const { return m_inboundKbps; }
    size_t GetTotalMutations() const { return m_totalMutations; }
    int GetPingMs() const { return m_pingMs; }

    // Thread-safe consume of received snapshot or deltas
    bool HasNewSnapshot() const { return m_hasNewSnapshot; }
    std::vector<std::vector<std::string>> TakeSnapshot();
    std::vector<CellDelta> TakeDeltas();

private:
    void WorkerLoop();
    void ParseLine(const std::string& line);

    std::string m_host = "127.0.0.1";
    int m_port = 9123;
    std::string m_password = "admin123";

    std::atomic<SocketState> m_state{ SocketState::Disconnected };
    std::string m_lastError;

    std::thread m_workerThread;
    std::atomic<bool> m_stopRequested{ false };

    // Socket handle
    uintptr_t m_socket = ~0ULL; // INVALID_SOCKET

    // Double buffering for UI consumption
    mutable std::mutex m_dataMutex;
    std::atomic<bool> m_hasNewSnapshot{ false };
    std::vector<std::vector<std::string>> m_snapshotBuffer;
    std::vector<CellDelta> m_deltaBuffer;

    // Telemetry tracking
    std::atomic<size_t> m_totalMutations{ 0 };
    std::atomic<size_t> m_totalBytes{ 0 };
    std::atomic<size_t> m_totalPackets{ 0 };
    std::atomic<float> m_packetsPerSec{ 0.0f };
    std::atomic<float> m_inboundKbps{ 0.0f };
    std::atomic<int> m_pingMs{ 0 };

    // Snapshot parsing temp state
    bool m_parsingSnapshot = false;
    std::vector<std::vector<std::string>> m_tempSnapshot;
};
