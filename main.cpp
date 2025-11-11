#include <winsock2.h>
#include <ws2tcpip.h>
#include <iostream>
#include <string>
#include <chrono>
#include <iomanip>

#pragma comment(lib, "ws2_32.lib")

const int ICMP_ECHO_REQUEST = 8;
const int ICMP_ECHO_REPLY = 0;
const int ICMP_HEADER_SIZE = 8;
const int ICMP_DATA_SIZE = 32;

// IP header structure for Windows
typedef struct ip_header {
    unsigned char  iph_verlen;     // Version and length
    unsigned char  iph_tos;        // Type of service
    unsigned short iph_length;     // Total length
    unsigned short iph_id;         // Identification
    unsigned short iph_offset;     // Flags and offset
    unsigned char  iph_ttl;        // Time to live
    unsigned char  iph_protocol;   // Protocol
    unsigned short iph_xsum;       // Checksum
    unsigned long  iph_src;        // Source address
    unsigned long  iph_dest;       // Destination address
} IP_HEADER;

struct icmp_echo_header {
    unsigned char type;
    unsigned char code;
    unsigned short checksum;
    unsigned short id;
    unsigned short sequence;
    unsigned long timestamp;  // Мы добавим timestamp в данные
};

struct icmp_packet {
    icmp_echo_header header;
    char data[ICMP_DATA_SIZE];
};

class WindowsPing {
private:
    WSADATA wsaData;
    SOCKET sock;
    sockaddr_in destAddr;

    unsigned short CalculateChecksum(unsigned short* buffer, int size) {
        unsigned long sum = 0;
        while (size > 1) {
            sum += *buffer++;
            size -= 2;
        }
        if (size > 0) {
            sum += *(unsigned char*)buffer;
        }
        sum = (sum >> 16) + (sum & 0xFFFF);
        sum += (sum >> 16);
        return (unsigned short)(~sum);
    }

    bool InitializeWinsock() {
        if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
            std::cout << "WSAStartup failed: " << WSAGetLastError() << std::endl;
            return false;
        }
        return true;
    }

    bool CreateSocket() {
        sock = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
        if (sock == INVALID_SOCKET) {
            std::cout << "Socket creation failed: " << WSAGetLastError() << std::endl;
            std::cout << "Note: Raw sockets require administrator privileges!" << std::endl;
            return false;
        }

        // Set timeout
        DWORD timeout = 2000; // 2 seconds
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeout, sizeof(timeout));

        return true;
    }

    bool ResolveAddress(const std::string& hostname) {
        destAddr.sin_family = AF_INET;

        // Try to resolve as IP address first
        if (inet_pton(AF_INET, hostname.c_str(), &destAddr.sin_addr) == 1) {
            return true;
        }

        // Resolve hostname
        addrinfo hints{};
        addrinfo* result = nullptr;

        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;

        if (getaddrinfo(hostname.c_str(), nullptr, &hints, &result) != 0) {
            std::cout << "Failed to resolve hostname: " << hostname << std::endl;
            return false;
        }

        destAddr.sin_addr = ((sockaddr_in*)result->ai_addr)->sin_addr;
        freeaddrinfo(result);

        return true;
    }

    unsigned long GetCurrentTimestamp() {
        auto now = std::chrono::system_clock::now();
        auto duration = now.time_since_epoch();
        auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(duration).count();
        return (unsigned long)milliseconds;
    }

    void PrintTimestamp(unsigned long timestamp) {
        auto time = std::chrono::system_clock::time_point(std::chrono::milliseconds(timestamp));
        auto time_t = std::chrono::system_clock::to_time_t(time);

        std::tm tm;
        localtime_s(&tm, &time_t);

        std::cout << std::put_time(&tm, "%H:%M:%S") << "."
            << std::setfill('0') << std::setw(3) << timestamp % 1000;
    }

public:
    WindowsPing() : sock(INVALID_SOCKET) {
        memset(&destAddr, 0, sizeof(destAddr));
    }

    ~WindowsPing() {
        if (sock != INVALID_SOCKET) {
            closesocket(sock);
        }
        WSACleanup();
    }

    bool Ping(const std::string& hostname, int count = 4) {
        if (!InitializeWinsock()) return false;
        if (!CreateSocket()) return false;
        if (!ResolveAddress(hostname)) {
            std::cout << "Failed to resolve: " << hostname << std::endl;
            return false;
        }

        char destIP[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &destAddr.sin_addr, destIP, INET_ADDRSTRLEN);

        std::cout << "Pinging " << hostname << " [" << destIP << "] with " << sizeof(icmp_packet) << " bytes of data:" << std::endl;
        std::cout << "Sending " << count << " ICMP Echo requests to " << destIP << ":" << std::endl << std::endl;

        int packetsSent = 0;
        int packetsReceived = 0;
        double minTime = 999999, maxTime = 0, totalTime = 0;

        for (int i = 1; i <= count; i++) {
            // Create ICMP echo request packet
            icmp_packet packet{};
            packet.header.type = ICMP_ECHO_REQUEST;
            packet.header.code = 0;
            packet.header.id = (unsigned short)GetCurrentProcessId();
            packet.header.sequence = (unsigned short)i;
            packet.header.timestamp = GetCurrentTimestamp(); // Сохраняем timestamp в данных

            // Fill data with pattern
            for (int j = 0; j < ICMP_DATA_SIZE; j++) {
                packet.data[j] = (char)j;
            }

            packet.header.checksum = 0;
            packet.header.checksum = CalculateChecksum((unsigned short*)&packet, sizeof(packet));

            auto startTime = std::chrono::high_resolution_clock::now();

            // Send packet
            int sendResult = sendto(sock, (char*)&packet, sizeof(packet), 0,
                (sockaddr*)&destAddr, sizeof(destAddr));

            if (sendResult == SOCKET_ERROR) {
                int error = WSAGetLastError();
                std::cout << "Send failed: " << error;
                if (error == 10013) {
                    std::cout << " (Access denied - run as Administrator!)";
                }
                std::cout << std::endl;
                continue;
            }
            packetsSent++;

            // Receive reply
            char buffer[1024];
            sockaddr_in fromAddr;
            int fromLen = sizeof(fromAddr);

            int received = recvfrom(sock, buffer, sizeof(buffer), 0,
                (sockaddr*)&fromAddr, &fromLen);

            auto endTime = std::chrono::high_resolution_clock::now();
            double responseTime = std::chrono::duration<double, std::milli>(endTime - startTime).count();

            if (received != SOCKET_ERROR) {
                // Parse IP header to get ICMP data
                IP_HEADER* ipHeader = (IP_HEADER*)buffer;
                int ipHeaderLen = (ipHeader->iph_verlen & 0x0F) * 4;

                // Check if we received enough data
                if (received >= ipHeaderLen + sizeof(icmp_echo_header)) {
                    icmp_echo_header* reply = (icmp_echo_header*)(buffer + ipHeaderLen);

                    if (reply->type == ICMP_ECHO_REPLY &&
                        reply->id == packet.header.id &&
                        reply->sequence == packet.header.sequence) {

                        packetsReceived++;

                        if (responseTime < minTime) minTime = responseTime;
                        if (responseTime > maxTime) maxTime = responseTime;
                        totalTime += responseTime;

                        std::cout << "Reply from " << destIP << ": ";
                        std::cout << "bytes=" << received - ipHeaderLen;
                        std::cout << " time=" << std::fixed << std::setprecision(2) << responseTime << "ms";
                        std::cout << " TTL=" << (int)ipHeader->iph_ttl;
                        std::cout << " seq=" << i << std::endl;

                        // Показываем timestamp отправки
                        std::cout << "    Sent at:     ";
                        PrintTimestamp(packet.header.timestamp);
                        std::cout << std::endl;

                        std::cout << "    Received at: ";
                        PrintTimestamp(GetCurrentTimestamp());
                        std::cout << std::endl;
                    }
                }
            }
            else {
                int error = WSAGetLastError();
                if (error != WSAETIMEDOUT) {
                    std::cout << "Receive error: " << error << " for seq=" << i << std::endl;
                }
                else {
                    std::cout << "Request timed out for seq=" << i << std::endl;
                }
            }

            // Wait before next ping
            if (i < count) {
                Sleep(1000);
            }
        }

        // Print statistics
        std::cout << std::endl << "Ping statistics for " << destIP << ":" << std::endl;
        std::cout << "    Packets: Sent = " << packetsSent << ", Received = " << packetsReceived;
        std::cout << ", Lost = " << packetsSent - packetsReceived;

        // Безопасный расчет процента потерь
        if (packetsSent > 0) {
            int packetLoss = (packetsSent - packetsReceived) * 100 / packetsSent;
            std::cout << " (" << packetLoss << "% loss)" << std::endl;
        }
        else {
            std::cout << " (N/A - no packets sent)" << std::endl;
        }

        if (packetsReceived > 0) {
            std::cout << "Approximate round trip times in milli-seconds:" << std::endl;
            std::cout << "    Minimum = " << minTime << "ms, Maximum = " << maxTime << "ms, Average = " << (totalTime / packetsReceived) << "ms" << std::endl;
        }

        return packetsReceived > 0;
    }
};

void ShowMenu() {
    std::cout << "=========================================" << std::endl;
    std::cout << "    Windows ICMP Ping Utility" << std::endl;
    std::cout << "=========================================" << std::endl;
    std::cout << "This program sends ICMP Echo requests" << std::endl;
    std::cout << "with timestamp information in payload." << std::endl;
    std::cout << "=========================================" << std::endl;
    std::cout << "IMPORTANT: Run as Administrator!" << std::endl;
    std::cout << "=========================================" << std::endl;
    std::cout << std::endl;
}

std::string GetInput() {
    std::string input;
    std::cout << "Enter IP address or hostname to ping: ";
    std::getline(std::cin, input);

    // Remove leading/trailing whitespace
    size_t start = input.find_first_not_of(" \t");
    size_t end = input.find_last_not_of(" \t");

    if (start == std::string::npos) {
        return ""; // Empty input
    }

    return input.substr(start, end - start + 1);
}

bool IsValidInput(const std::string& input) {
    if (input.empty()) {
        return false;
    }

    // Check if it's a valid IP address
    sockaddr_in sa;
    if (inet_pton(AF_INET, input.c_str(), &(sa.sin_addr)) == 1) {
        return true;
    }

    // Check if it contains at least one dot (basic hostname validation)
    if (input.find('.') != std::string::npos) {
        return true;
    }

    // Allow localhost
    if (input == "localhost") {
        return true;
    }

    return false;
}

int main() {
    WindowsPing ping;

    ShowMenu();

    while (true) {
        std::string target = GetInput();

        if (target.empty()) {
            std::cout << "No input provided. Exiting..." << std::endl;
            break;
        }

        if (!IsValidInput(target)) {
            std::cout << "Error: Invalid input. Please enter a valid IP address or hostname." << std::endl;
            std::cout << "Examples: 192.168.1.1, google.com, localhost" << std::endl << std::endl;
            continue;
        }

        std::cout << std::endl;

        if (!ping.Ping(target)) {
            std::cout << "Ping completed with packet loss." << std::endl;
        }

        std::cout << std::endl;
        std::cout << "=========================================" << std::endl;
        std::cout << "Press Enter to ping another target or type 'exit' to quit: ";

        std::string continueChoice;
        std::getline(std::cin, continueChoice);

        if (continueChoice == "exit" || continueChoice == "quit" || continueChoice == "q") {
            break;
        }

        std::cout << std::endl;
    }

    std::cout << "Thank you for using Windows ICMP Ping Utility!" << std::endl;
    return 0;
}