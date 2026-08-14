#define WIN32_LEAN_AND_MEAN
#include "SocketClient.h"
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <sstream>
#include <iostream>

#pragma comment(lib, "ws2_32.lib")

static bool g_wsaInitialized = false;

static void EnsureWsa() {
    if (!g_wsaInitialized) {
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
        g_wsaInitialized = true;
    }
}

SocketDbClient::SocketDbClient() {
    EnsureWsa();
}

SocketDbClient::~SocketDbClient() {
    Disconnect();
}

std::string SocketDbClient::GetStateString() const {
    switch (m_state.load()) {
    case SocketState::Disconnected: return "DISCONNECTED";
    case SocketState::Connecting: return "CONNECTING...";
    case SocketState::Authenticating: return "AUTHENTICATING...";
    case SocketState::Connected: return "LIVE_CONNECTED";
    case SocketState::AuthFailed: return "AUTH_FAILED (BAD PASSWORD)";
    case SocketState::ConnectionError: return "CONNECTION_ERROR";
    default: return "UNKNOWN";
    }
}

void SocketDbClient::Connect(const std::string& host, int port, const std::string& password) {
    Disconnect();

    m_host = host;
    m_port = port;
    m_password = password;
    m_stopRequested = false;
    m_state = SocketState::Connecting;
    m_lastError = "";

    m_workerThread = std::thread(&SocketDbClient::WorkerLoop, this);
}

void SocketDbClient::Disconnect() {
    m_stopRequested = true;
    if (m_socket != (uintptr_t)INVALID_SOCKET) {
        closesocket((SOCKET)m_socket);
        m_socket = (uintptr_t)INVALID_SOCKET;
    }
    if (m_workerThread.joinable()) {
        m_workerThread.join();
    }
    m_state = SocketState::Disconnected;
}

std::vector<std::vector<std::string>> SocketDbClient::TakeSnapshot() {
    std::lock_guard<std::mutex> lock(m_dataMutex);
    m_hasNewSnapshot = false;
    std::vector<std::vector<std::string>> snapshot = std::move(m_snapshotBuffer);
    m_snapshotBuffer.clear();
    return snapshot;
}

std::vector<CellDelta> SocketDbClient::TakeDeltas() {
    std::lock_guard<std::mutex> lock(m_dataMutex);
    std::vector<CellDelta> deltas = std::move(m_deltaBuffer);
    m_deltaBuffer.clear();
    return deltas;
}

static std::vector<std::string> Split(const std::string& s, char delimiter) {
    std::vector<std::string> tokens;
    std::string token;
    std::istringstream tokenStream(s);
    while (std::getline(tokenStream, token, delimiter)) {
        tokens.push_back(token);
    }
    return tokens;
}

void SocketDbClient::ParseLine(const std::string& line) {
    if (line.empty()) return;

    if (line.rfind("TERM_DB_SERVER", 0) == 0) {
        // Send password auth command
        m_state = SocketState::Authenticating;
        std::string authCmd = "AUTH " + m_password + "\n";
        send((SOCKET)m_socket, authCmd.c_str(), (int)authCmd.size(), 0);
        return;
    }

    if (line.rfind("AUTH_OK", 0) == 0) {
        m_state = SocketState::Connected;
        return;
    }

    if (line.rfind("AUTH_FAIL", 0) == 0) {
        m_state = SocketState::AuthFailed;
        m_lastError = "Authentication rejected: Invalid password";
        return;
    }

    if (line.rfind("SNAPSHOT_BEGIN", 0) == 0) {
        m_parsingSnapshot = true;
        m_tempSnapshot.clear();
        m_tempSnapshot.reserve(1500);
        return;
    }

    if (line.rfind("SNAPSHOT_END", 0) == 0) {
        m_parsingSnapshot = false;
        {
            std::lock_guard<std::mutex> lock(m_dataMutex);
            m_snapshotBuffer = std::move(m_tempSnapshot);
            m_hasNewSnapshot = true;
        }
        return;
    }

    if (m_parsingSnapshot) {
        // Line format: idx|col0|col1|...|col15
        auto parts = Split(line, '|');
        if (parts.size() >= 2) {
            std::vector<std::string> cells;
            for (size_t i = 1; i < parts.size(); ++i) {
                cells.push_back(parts[i]);
            }
            m_tempSnapshot.push_back(cells);
        }
        return;
    }

    if (line.rfind("DELTA", 0) == 0) {
        return;
    }

    // Single row delta: idx|col0|col1|...|col15
    auto parts = Split(line, '|');
    if (parts.size() >= 2) {
        try {
            size_t rowIdx = (size_t)std::stoull(parts[0]);
            CellDelta delta;
            delta.rowIndex = rowIdx;
            for (size_t i = 1; i < parts.size(); ++i) {
                delta.cells.push_back(parts[i]);
            }

            {
                std::lock_guard<std::mutex> lock(m_dataMutex);
                m_deltaBuffer.push_back(delta);
            }
            m_totalMutations++;
        } catch (...) {}
    }
}

void SocketDbClient::WorkerLoop() {
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        m_state = SocketState::ConnectionError;
        m_lastError = "Socket creation failed";
        return;
    }

    // Set receive timeout
    DWORD timeout = 2000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));

    sockaddr_in serverAddr{};
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_port = htons((u_short)m_port);
    inet_pton(AF_INET, m_host.c_str(), &serverAddr.sin_addr);

    if (connect(sock, (sockaddr*)&serverAddr, sizeof(serverAddr)) == SOCKET_ERROR) {
        m_state = SocketState::ConnectionError;
        m_lastError = "Connection failed to " + m_host + ":" + std::to_string(m_port);
        closesocket(sock);
        return;
    }

    m_socket = (uintptr_t)sock;

    char buffer[16384];
    std::string lineAccumulator;

    auto lastRateCheck = std::chrono::steady_clock::now();
    size_t bytesInPeriod = 0;
    size_t packetsInPeriod = 0;

    while (!m_stopRequested) {
        int bytes = recv(sock, buffer, sizeof(buffer) - 1, 0);
        if (bytes > 0) {
            bytesInPeriod += bytes;
            packetsInPeriod++;
            m_totalBytes += bytes;
            m_totalPackets++;

            buffer[bytes] = '\0';
            lineAccumulator.append(buffer, bytes);

            size_t pos = 0;
            while ((pos = lineAccumulator.find('\n')) != std::string::npos) {
                std::string line = lineAccumulator.substr(0, pos);
                lineAccumulator.erase(0, pos + 1);
                while (!line.empty() && line.back() == '\r') line.pop_back();
                ParseLine(line);
            }
        } else if (bytes == 0) {
            // Disconnected by server
            if (m_state == SocketState::Connected) {
                m_state = SocketState::Disconnected;
            }
            break;
        } else {
            int err = WSAGetLastError();
            if (err == WSAETIMEDOUT) {
                continue;
            }
            if (!m_stopRequested && m_state == SocketState::Connected) {
                m_state = SocketState::ConnectionError;
                m_lastError = "Connection dropped";
            }
            break;
        }

        // Compute rates every 500ms
        auto now = std::chrono::steady_clock::now();
        auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastRateCheck).count();
        if (elapsedMs >= 500) {
            m_inboundKbps = (float)(bytesInPeriod * 8.0f) / (float)elapsedMs; // kbps
            m_packetsPerSec = (float)(packetsInPeriod * 1000.0f) / (float)elapsedMs;
            bytesInPeriod = 0;
            packetsInPeriod = 0;
            lastRateCheck = now;
        }
    }

    closesocket(sock);
    m_socket = (uintptr_t)INVALID_SOCKET;
    if (m_state != SocketState::AuthFailed) {
        m_state = SocketState::Disconnected;
    }
}
