#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "Ws2_32.lib")
#endif

using byte_t = std::uint8_t;

static constexpr std::size_t HEADER_SIZE = 20;
static constexpr std::size_t MAX_PAYLOAD = 512;

static std::uint16_t get_u16(const byte_t *data)
{
    return static_cast<std::uint16_t>(data[0]) |
           (static_cast<std::uint16_t>(data[1]) << 8);
}

static std::uint32_t get_u32(const byte_t *data)
{
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

static std::uint64_t get_u64(const byte_t *data)
{
    std::uint64_t value = 0;
    for (unsigned int i = 0; i < 8; ++i)
    {
        value |= static_cast<std::uint64_t>(data[i]) << (i * 8);
    }
    return value;
}

static void put_u16(byte_t *data, std::uint16_t value)
{
    data[0] = static_cast<byte_t>(value);
    data[1] = static_cast<byte_t>(value >> 8);
}

static void put_u32(byte_t *data, std::uint32_t value)
{
    for (unsigned int i = 0; i < 4; ++i)
    {
        data[i] = static_cast<byte_t>(value >> (i * 8));
    }
}

static std::uint32_t crc_update(
    std::uint32_t crc,
    const byte_t *data,
    std::size_t len)
{
    for (std::size_t i = 0; i < len; ++i)
    {
        crc ^= data[i];
        for (unsigned int bit = 0; bit < 8; ++bit)
        {
            crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
        }
    }
    return crc;
}

static std::uint32_t frame_crc(const byte_t *frame, std::size_t payload_len)
{
    std::uint32_t crc = 0xFFFFFFFFU;
    crc = crc_update(crc, frame + 4, 12);
    crc = crc_update(crc, frame + HEADER_SIZE, payload_len);
    return crc ^ 0xFFFFFFFFU;
}

static std::vector<byte_t> make_frame(
    byte_t type,
    std::uint32_t seq,
    const std::vector<byte_t> &payload)
{
    std::vector<byte_t> frame(HEADER_SIZE + payload.size(), 0);
    frame[0] = 'A';
    frame[1] = 'X';
    frame[2] = 'V';
    frame[3] = 'S';
    frame[4] = 1;
    frame[5] = type;
    put_u16(frame.data() + 6, 0);
    put_u32(frame.data() + 8, seq);
    put_u32(frame.data() + 12, static_cast<std::uint32_t>(payload.size()));
    std::copy(payload.begin(), payload.end(), frame.begin() + HEADER_SIZE);
    put_u32(frame.data() + 16, frame_crc(frame.data(), payload.size()));
    return frame;
}

static bool send_all(SOCKET sock, const std::vector<byte_t> &data)
{
    std::size_t sent_total = 0;
    while (sent_total < data.size())
    {
        int sent = send(
            sock,
            reinterpret_cast<const char *>(data.data() + sent_total),
            static_cast<int>(data.size() - sent_total),
            0);
        if (sent == SOCKET_ERROR || sent == 0)
        {
            std::cerr << "send failed: " << WSAGetLastError() << "\n";
            return false;
        }
        sent_total += static_cast<std::size_t>(sent);
    }
    return true;
}

static bool send_request(
    SOCKET sock,
    byte_t type,
    const std::vector<byte_t> &payload,
    std::uint32_t &seq)
{
    std::vector<byte_t> frame = make_frame(type, seq++, payload);
    return send_all(sock, frame);
}

static void print_hex(std::uint64_t value)
{
    std::cout << "0x" << std::hex << std::setw(16) << std::setfill('0')
              << value << std::dec << std::setfill(' ');
}

static void print_status(const byte_t *payload, std::size_t len)
{
    if (len < 78)
    {
        std::cerr << "STATUS payload too short: " << len << "\n";
        return;
    }

    std::cout << "STATUS\n"
              << "  kernel: ";
    print_hex(get_u64(payload));
    std::cout << " - ";
    print_hex(get_u64(payload + 8));
    std::cout << "\n  heap: ";
    print_hex(get_u64(payload + 16));
    std::cout << " - ";
    print_hex(get_u64(payload + 24));
    std::cout << "\n  process memory: ";
    print_hex(get_u64(payload + 32));
    std::cout << " - ";
    print_hex(get_u64(payload + 40));
    std::cout << "\n  file memory: ";
    print_hex(get_u64(payload + 48));
    std::cout << " - ";
    print_hex(get_u64(payload + 56));
    std::cout << "\n  MM offsets top/bottom/temp: "
              << get_u16(payload + 64) << "/"
              << get_u16(payload + 66) << "/"
              << get_u16(payload + 68)
              << "\n  allocated processes: " << get_u16(payload + 70)
              << ", current pid/state: "
              << static_cast<unsigned int>(payload[72]) << "/"
              << static_cast<unsigned int>(payload[73])
              << ", tx drops: " << get_u32(payload + 74) << "\n";
}

static bool request_process_page(
    SOCKET sock,
    std::uint16_t cursor,
    std::uint32_t &seq)
{
    std::vector<byte_t> payload(2);
    put_u16(payload.data(), cursor);
    std::cout << "Requesting process page from cursor " << cursor << "\n";
    return send_request(sock, 0x03, payload, seq);
}

static bool handle_frame(
    SOCKET sock,
    const std::vector<byte_t> &frame,
    std::uint32_t &seq)
{
    byte_t type = frame[5];
    std::uint16_t flags = get_u16(frame.data() + 6);
    std::uint32_t request_seq = get_u32(frame.data() + 8);
    std::uint32_t payload_len = get_u32(frame.data() + 12);
    const byte_t *payload = frame.data() + HEADER_SIZE;

    std::cout << "Frame type=0x" << std::hex << static_cast<unsigned int>(type)
              << std::dec << ", seq=" << request_seq
              << ", bytes=" << payload_len << "\n";

    if (type == 0x40 || type == 0x81)
    {
        if (payload_len < 8)
        {
            std::cerr << "Handshake payload too short\n";
            return true;
        }
        std::cout << "  protocol " << get_u16(payload) << "."
                  << get_u16(payload + 2) << ", capabilities=0x"
                  << std::hex << get_u32(payload + 4) << std::dec << "\n";
    }
    else if (type == 0x41 || type == 0x82)
    {
        print_status(payload, payload_len);
    }
    else if (type == 0x83)
    {
        if (payload_len < 4)
        {
            std::cerr << "PROCESS_LIST payload too short\n";
            return true;
        }

        std::uint16_t cursor = get_u16(payload);
        std::uint16_t count = get_u16(payload + 2);
        if (payload_len < 4 + static_cast<std::uint32_t>(count) * 32)
        {
            std::cerr << "PROCESS_LIST records truncated\n";
            return true;
        }

        std::cout << "PROCESS_LIST count=" << count
                  << ", next cursor=" << cursor << "\n";
        for (std::uint16_t i = 0; i < count; ++i)
        {
            const byte_t *record = payload + 4 + i * 32;
            std::cout << "  pid=" << static_cast<unsigned int>(record[0])
                      << ", parent=" << static_cast<unsigned int>(record[1])
                      << ", state=" << static_cast<unsigned int>(record[2])
                      << ", mm=" << get_u16(record + 4)
                      << ", heap=";
            print_hex(get_u64(record + 8));
            std::cout << " - ";
            print_hex(get_u64(record + 24));
            std::cout << "\n";
        }

        if ((flags & 1) != 0 && cursor < 256)
        {
            return request_process_page(sock, cursor, seq);
        }
    }
    else if (type == 0xFF && payload_len >= 2)
    {
        std::cerr << "Guest error for request 0x" << std::hex
                  << static_cast<unsigned int>(payload[0]) << std::dec
                  << ", code=" << static_cast<unsigned int>(payload[1])
                  << "\n";
    }

    return true;
}

static bool parse_frames(
    SOCKET sock,
    std::vector<byte_t> &buffer,
    std::uint32_t &seq)
{
    while (buffer.size() >= 4)
    {
        if (buffer[0] != 'A' || buffer[1] != 'X' ||
            buffer[2] != 'V' || buffer[3] != 'S')
        {
            buffer.erase(buffer.begin());
            continue;
        }

        if (buffer.size() < HEADER_SIZE)
        {
            return true;
        }

        std::uint32_t payload_len = get_u32(buffer.data() + 12);
        if (buffer[4] != 1 || payload_len > MAX_PAYLOAD)
        {
            std::cerr << "Invalid version or payload length\n";
            buffer.erase(buffer.begin());
            continue;
        }

        std::size_t frame_len = HEADER_SIZE + payload_len;
        if (buffer.size() < frame_len)
        {
            return true;
        }

        if (get_u32(buffer.data() + 16) !=
            frame_crc(buffer.data(), payload_len))
        {
            std::cerr << "CRC mismatch; resynchronizing\n";
            buffer.erase(buffer.begin());
            continue;
        }

        std::vector<byte_t> frame(buffer.begin(), buffer.begin() + frame_len);
        if (!handle_frame(sock, frame, seq))
        {
            return false;
        }
        buffer.erase(buffer.begin(), buffer.begin() + frame_len);
    }

    return true;
}

static SOCKET connect_to(const char *host, const char *port)
{
    addrinfo hints = {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    addrinfo *addresses = nullptr;
    int result = getaddrinfo(host, port, &hints, &addresses);
    if (result != 0)
    {
        std::cerr << "getaddrinfo failed: " << result << "\n";
        return INVALID_SOCKET;
    }

    SOCKET sock = INVALID_SOCKET;
    for (addrinfo *addr = addresses; addr != nullptr; addr = addr->ai_next)
    {
        sock = socket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);
        if (sock == INVALID_SOCKET)
        {
            continue;
        }
        if (connect(sock, addr->ai_addr, static_cast<int>(addr->ai_addrlen)) == 0)
        {
            break;
        }
        closesocket(sock);
        sock = INVALID_SOCKET;
    }

    freeaddrinfo(addresses);
    if (sock == INVALID_SOCKET)
    {
        std::cerr << "Unable to connect to " << host << ":" << port
                  << " (Winsock " << WSAGetLastError() << ")\n";
    }
    return sock;
}

int main(int argc, char **argv)
{
    if (argc > 3)
    {
        std::cerr << "Usage: axpgm.exe [host] [port]\n";
        return 2;
    }

    const char *host = argc >= 2 ? argv[1] : "127.0.0.1";
    const char *port = argc >= 3 ? argv[2] : "4555";

    WSADATA wsa_data;
    int result = WSAStartup(MAKEWORD(2, 2), &wsa_data);
    if (result != 0)
    {
        std::cerr << "WSAStartup failed: " << result << "\n";
        return 1;
    }

    SOCKET sock = connect_to(host, port);
    if (sock == INVALID_SOCKET)
    {
        WSACleanup();
        return 1;
    }

    std::cout << "Connected to QEMU VirtIO Serial socket "
              << host << ":" << port << "\n";

    std::uint32_t seq = 1;
    bool ok = send_request(sock, 0x01, {}, seq) &&
              send_request(sock, 0x02, {}, seq) &&
              request_process_page(sock, 0, seq);

    std::vector<byte_t> buffer;
    byte_t chunk[1024];
    while (ok)
    {
        int received = recv(
            sock,
            reinterpret_cast<char *>(chunk),
            sizeof(chunk),
            0);
        if (received == 0)
        {
            std::cout << "QEMU closed the connection\n";
            break;
        }
        if (received == SOCKET_ERROR)
        {
            std::cerr << "recv failed: " << WSAGetLastError() << "\n";
            ok = false;
            break;
        }

        buffer.insert(buffer.end(), chunk, chunk + received);
        ok = parse_frames(sock, buffer, seq);
    }

    shutdown(sock, SD_BOTH);
    closesocket(sock);
    WSACleanup();
    return ok ? 0 : 1;
}