#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iostream>
#include <vector>
#include <string>
#include <sstream>
#include <iomanip>
#include <random>
#include <thread>
#include <mutex>
#include <atomic>
#include <chrono>
#include <algorithm>

#pragma comment(lib, "ws2_32.lib")

struct ServerRow {
    std::string symbol;
    double price = 100.0;
    double changePct = 0.0;
    double bid = 99.9;
    double ask = 100.1;
    double spread = 0.2;
    double volume = 50000.0;
    int tradesSec = 120;
    int orderDepth = 450;
    double vwap = 100.0;
    double high24h = 105.0;
    double low24h = 95.0;
    int latencyUs = 45;
    std::string status = "Active";
    std::string timestamp;
    std::string matchId;
};

class RealTimeDbEngine {
public:
    RealTimeDbEngine(int rowCount = 1500) : m_rowCount(rowCount), m_running(true) {
        InitializeRows();
    }

    void InitializeRows() {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_rows.clear();
        m_rows.reserve(m_rowCount);

        const char* baseSymbols[] = {
            "BTC", "ETH", "SOL", "NVDA", "AAPL", "MSFT", "AMZN", "GOOGL",
            "TSLA", "AMD", "META", "AVGO", "QCOM", "ARM", "INTC", "PLTR",
            "COIN", "MSTR", "NFLX", "ORCL", "CRM", "ADBE", "CSCO", "TXN"
        };
        const char* quoteCurrencies[] = { "USD", "USDT", "EUR", "USDC" };
        const char* statuses[] = { "Active", "Active", "Active", "Surge", "Volatile", "Rebalancing" };

        std::mt19937 rng(1337);

        for (int i = 0; i < m_rowCount; ++i) {
            ServerRow row;
            std::string base = baseSymbols[rng() % 24];
            std::string quote = quoteCurrencies[rng() % 4];
            int pairId = (i / 96) + 1;
            row.symbol = base + (pairId > 1 ? ("-" + std::to_string(pairId)) : "") + "/" + quote;
            
            row.price = 10.0 + (rng() % 95000) / 10.0;
            row.changePct = ((rng() % 3000) - 1500) / 100.0;
            row.spread = (rng() % 100) / 100.0 + 0.01;
            row.bid = row.price - row.spread * 0.5;
            row.ask = row.price + row.spread * 0.5;
            row.volume = 1000.0 + (rng() % 500000);
            row.tradesSec = 10 + (rng() % 950);
            row.orderDepth = 50 + (rng() % 2500);
            row.vwap = row.price * (1.0 + ((rng() % 200) - 100) / 10000.0);
            row.high24h = row.price * (1.0 + (rng() % 150) / 1000.0);
            row.low24h = row.price * (1.0 - (rng() % 150) / 1000.0);
            row.latencyUs = 15 + (rng() % 120);
            row.status = statuses[rng() % 6];
            row.timestamp = GetCurrentTimestampStr();
            row.matchId = "M-" + std::to_string(1000000 + i);

            m_rows.push_back(row);
        }
    }

    std::string GetCurrentTimestampStr() {
        auto now = std::chrono::system_clock::now();
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
        time_t t = std::chrono::system_clock::to_time_t(now);
        tm tmStruct;
        localtime_s(&tmStruct, &t);
        std::ostringstream ss;
        ss << std::setw(2) << std::setfill('0') << tmStruct.tm_hour << ":"
           << std::setw(2) << std::setfill('0') << tmStruct.tm_min << ":"
           << std::setw(2) << std::setfill('0') << tmStruct.tm_sec << "."
           << std::setw(3) << std::setfill('0') << ms.count();
        return ss.str();
    }

    std::string RowToString(const ServerRow& r) {
        std::ostringstream ss;
        ss << r.symbol << "|"
           << std::fixed << std::setprecision(2) << "$" << r.price << "|"
           << std::fixed << std::setprecision(2) << (r.changePct >= 0 ? "+" : "") << r.changePct << "%|"
           << std::fixed << std::setprecision(2) << "$" << r.bid << "|"
           << std::fixed << std::setprecision(2) << "$" << r.ask << "|"
           << std::fixed << std::setprecision(2) << "$" << r.spread << "|"
           << std::fixed << std::setprecision(0) << r.volume << "|"
           << r.tradesSec << "|"
           << r.orderDepth << "|"
           << std::fixed << std::setprecision(2) << "$" << r.vwap << "|"
           << std::fixed << std::setprecision(2) << "$" << r.high24h << "|"
           << std::fixed << std::setprecision(2) << "$" << r.low24h << "|"
           << r.latencyUs << "|"
           << r.status << "|"
           << r.timestamp << "|"
           << r.matchId;
        return ss.str();
    }

    std::string GetFullSnapshot() {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::ostringstream ss;
        ss << "SNAPSHOT_BEGIN " << m_rows.size() << "\n";
        for (size_t i = 0; i < m_rows.size(); ++i) {
            ss << i << "|" << RowToString(m_rows[i]) << "\n";
        }
        ss << "SNAPSHOT_END\n";
        return ss.str();
    }

    // Mutate and shuffle a batch of rows rapidly
    std::string MutateAndGenerateDelta(int mutateCount = 45, bool doShuffle = false) {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::string ts = GetCurrentTimestampStr();
        std::vector<size_t> updatedIndices;

        const char* statuses[] = { "Active", "Active", "Active", "Surge", "Volatile", "Rebalancing" };

        if (doShuffle) {
            // Shuffle a slice of rows
            int startIdx = m_rng() % (m_rowCount - 60);
            std::shuffle(m_rows.begin() + startIdx, m_rows.begin() + startIdx + 50, m_rng);
            for (int i = 0; i < 50; ++i) {
                updatedIndices.push_back(startIdx + i);
            }
        }

        // Pick random rows to mutate rapidly
        for (int k = 0; k < mutateCount; ++k) {
            size_t idx = m_rng() % m_rows.size();
            ServerRow& row = m_rows[idx];

            double deltaPct = ((int)(m_rng() % 200) - 100) / 1000.0; // +/- 0.1%
            row.price = max(0.5, row.price * (1.0 + deltaPct));
            row.changePct += deltaPct * 10.0;
            row.spread = (m_rng() % 80) / 100.0 + 0.01;
            row.bid = row.price - row.spread * 0.5;
            row.ask = row.price + row.spread * 0.5;
            row.volume += (m_rng() % 500);
            row.tradesSec = 20 + (m_rng() % 980);
            row.orderDepth = max(10, row.orderDepth + (int)(m_rng() % 41) - 20);
            row.latencyUs = 10 + (m_rng() % 80);
            if (m_rng() % 25 == 0) {
                row.status = statuses[m_rng() % 6];
            }
            row.timestamp = ts;
            row.matchId = "M-" + std::to_string(2000000 + m_rng() % 9000000);

            if (std::find(updatedIndices.begin(), updatedIndices.end(), idx) == updatedIndices.end()) {
                updatedIndices.push_back(idx);
            }
        }

        std::ostringstream ss;
        ss << "DELTA " << updatedIndices.size() << "\n";
        for (size_t idx : updatedIndices) {
            ss << idx << "|" << RowToString(m_rows[idx]) << "\n";
        }
        return ss.str();
    }

    int GetRowCount() const { return m_rowCount; }

private:
    int m_rowCount;
    std::vector<ServerRow> m_rows;
    std::mutex m_mutex;
    std::mt19937 m_rng{ std::random_device{}() };
    std::atomic<bool> m_running;
};

struct ClientSession {
    SOCKET socket = INVALID_SOCKET;
    bool authenticated = false;
    std::string ip;
};

int main(int argc, char* argv[]) {
    int port = 9123;
    std::string password = "admin123";
    int updateRateHz = 25; // 25 updates per sec (every 40ms)

    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "-p" && i + 1 < argc) port = std::stoi(argv[++i]);
        if (std::string(argv[i]) == "-auth" && i + 1 < argc) password = argv[++i];
        if (std::string(argv[i]) == "-hz" && i + 1 < argc) updateRateHz = std::stoi(argv[++i]);
    }

    std::cout << "========================================================\n";
    std::cout << "  REAL-TIME DATABASE ENGINE (1500 ROWS LIVE STREAM)     \n";
    std::cout << "========================================================\n";
    std::cout << "[*] Port: " << port << "\n";
    std::cout << "[*] Auth Password: " << password << "\n";
    std::cout << "[*] Target Mutation Frequency: " << updateRateHz << " Hz\n";
    std::cout << "[*] Total In-Memory Rows: 1,500\n\n";

    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        std::cerr << "[ERROR] WSAStartup failed.\n";
        return 1;
    }

    SOCKET listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSock == INVALID_SOCKET) {
        std::cerr << "[ERROR] Failed to create socket.\n";
        WSACleanup();
        return 1;
    }

    BOOL opt = TRUE;
    setsockopt(listenSock, SOL_SOCKET, SO_REUSEADDR, (char*)&opt, sizeof(opt));

    sockaddr_in serverAddr{};
    serverAddr.sin_family = AF_INET;
    serverAddr.sin_addr.s_addr = INADDR_ANY;
    serverAddr.sin_port = htons((u_short)port);

    if (bind(listenSock, (sockaddr*)&serverAddr, sizeof(serverAddr)) == SOCKET_ERROR) {
        std::cerr << "[ERROR] Bind failed on port " << port << ".\n";
        closesocket(listenSock);
        WSACleanup();
        return 1;
    }

    if (listen(listenSock, SOMAXCONN) == SOCKET_ERROR) {
        std::cerr << "[ERROR] Listen failed.\n";
        closesocket(listenSock);
        WSACleanup();
        return 1;
    }

    std::cout << "[READY] Listening for GUI socket clients on 0.0.0.0:" << port << "...\n";

    RealTimeDbEngine dbEngine(1500);

    std::vector<std::shared_ptr<ClientSession>> clients;
    std::mutex clientMutex;
    std::atomic<bool> serverRunning(true);

    // Background Thread: High-Speed Mutation & Broadcast Engine
    std::thread broadcasterThread([&]() {
        int tickCounter = 0;
        while (serverRunning) {
            auto startTime = std::chrono::steady_clock::now();
            tickCounter++;

            bool doShuffle = (tickCounter % 50 == 0); // Periodic row shuffle
            int mutateRows = 30 + (rand() % 40);      // 30 to 70 rows per tick
            std::string deltaPacket = dbEngine.MutateAndGenerateDelta(mutateRows, doShuffle);

            {
                std::lock_guard<std::mutex> lock(clientMutex);
                for (auto it = clients.begin(); it != clients.end(); ) {
                    auto& client = *it;
                    if (client->authenticated && client->socket != INVALID_SOCKET) {
                        int sent = send(client->socket, deltaPacket.c_str(), (int)deltaPacket.size(), 0);
                        if (sent == SOCKET_ERROR) {
                            std::cout << "[-] Client disconnected: " << client->ip << "\n";
                            closesocket(client->socket);
                            it = clients.erase(it);
                            continue;
                        }
                    }
                    ++it;
                }
            }

            int sleepMs = 1000 / updateRateHz;
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - startTime).count();
            int remainingSleep = sleepMs - (int)elapsed;
            if (remainingSleep > 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(remainingSleep));
            }
        }
    });

    // Main Thread: Accept Connections & Handle Auth Handshake
    while (serverRunning) {
        sockaddr_in clientAddr{};
        int clientLen = sizeof(clientAddr);
        SOCKET clientSock = accept(listenSock, (sockaddr*)&clientAddr, &clientLen);
        if (clientSock == INVALID_SOCKET) break;

        char ipBuf[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &clientAddr.sin_addr, ipBuf, sizeof(ipBuf));
        std::string clientIp = std::string(ipBuf) + ":" + std::to_string(ntohs(clientAddr.sin_port));
        std::cout << "[+] New connection from " << clientIp << "\n";

        // Spawn client handler thread
        std::thread([&, clientSock, clientIp]() {
            auto session = std::make_shared<ClientSession>();
            session->socket = clientSock;
            session->ip = clientIp;

            // Send banner
            std::string banner = "TERM_DB_SERVER_V1.0 AUTH_REQUIRED\n";
            send(clientSock, banner.c_str(), (int)banner.size(), 0);

            char buffer[1024];
            while (serverRunning) {
                int bytes = recv(clientSock, buffer, sizeof(buffer) - 1, 0);
                if (bytes <= 0) break;
                buffer[bytes] = '\0';

                std::string line(buffer);
                // Strip CR/LF
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();

                if (line.rfind("AUTH ", 0) == 0) {
                    std::string authPass = line.substr(5);
                    if (authPass == password) {
                        session->authenticated = true;
                        std::cout << "[AUTH_OK] Client " << clientIp << " authenticated successfully.\n";
                        
                        std::string authOk = "AUTH_OK ROWS=1500 COLS=16\n";
                        send(clientSock, authOk.c_str(), (int)authOk.size(), 0);

                        // Send schema
                        std::string schema = "SCHEMA:Symbol,Price,24h_Change,Bid,Ask,Spread,Volume_24h,Trades_Sec,Order_Depth,VWAP,High_24h,Low_24h,Latency_us,Status,Timestamp,Match_ID\n";
                        send(clientSock, schema.c_str(), (int)schema.size(), 0);

                        // Send full 1500 snapshot
                        std::string snapshot = dbEngine.GetFullSnapshot();
                        send(clientSock, snapshot.c_str(), (int)snapshot.size(), 0);

                        {
                            std::lock_guard<std::mutex> lock(clientMutex);
                            clients.push_back(session);
                        }
                    } else {
                        std::cout << "[AUTH_FAIL] Client " << clientIp << " failed authentication.\n";
                        std::string authFail = "AUTH_FAIL INVALID_PASSWORD\n";
                        send(clientSock, authFail.c_str(), (int)authFail.size(), 0);
                        closesocket(clientSock);
                        return;
                    }
                } else if (line == "PING") {
                    std::string pong = "PONG " + std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) + "\n";
                    send(clientSock, pong.c_str(), (int)pong.size(), 0);
                }
            }

            closesocket(clientSock);
        }).detach();
    }

    serverRunning = false;
    if (broadcasterThread.joinable()) broadcasterThread.join();
    closesocket(listenSock);
    WSACleanup();
    return 0;
}
