#include <atomic>
#include <cstring>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "network_internal.h"

namespace net {
namespace {

constexpr char kTag[] = "dns";
constexpr uint16_t kDnsPort = 53;
constexpr size_t kMaxPacket = 512;
constexpr size_t kHeaderLen = 12;
constexpr size_t kAnswerLen = 16;

std::atomic<bool> s_active{false};
std::atomic<uint32_t> s_answer{0};
bool s_started = false;

// Rewrites a query in place into a response that resolves A/IN to the portal
// address. Returns the response length, or 0 to drop the packet.
size_t build_response(uint8_t *buf, size_t len)
{
    if (len < kHeaderLen) {
        return 0;
    }
    const bool is_response = buf[2] & 0x80;
    const uint8_t opcode = (buf[2] >> 3) & 0x0F;
    const uint16_t qdcount = (buf[4] << 8) | buf[5];
    if (is_response || opcode != 0 || qdcount == 0) {
        return 0;
    }

    size_t p = kHeaderLen;
    while (p < len && buf[p] != 0) {
        if (buf[p] & 0xC0) {
            return 0;  // compression pointers are not valid in a question name
        }
        p += buf[p] + 1;
    }
    if (p + 5 > len) {
        return 0;
    }
    p += 1;
    const uint16_t qtype = (buf[p] << 8) | buf[p + 1];
    const uint16_t qclass = (buf[p + 2] << 8) | buf[p + 3];
    p += 4;

    const bool answer = qtype == 1 && qclass == 1;
    if (answer && p + kAnswerLen > kMaxPacket) {
        return 0;
    }

    buf[2] = 0x80 | (buf[2] & 0x01);  // QR=1, opcode 0, keep RD
    buf[3] = 0x80;                     // RA=1, NOERROR
    buf[4] = 0;
    buf[5] = 1;
    buf[6] = 0;
    buf[7] = answer ? 1 : 0;
    std::memset(&buf[8], 0, 4);

    if (answer) {
        const uint32_t ip = s_answer.load();
        const uint8_t rr[] = {0xC0, 0x0C, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x3C, 0x00, 0x04};
        std::memcpy(&buf[p], rr, sizeof(rr));
        std::memcpy(&buf[p + sizeof(rr)], &ip, 4);
        p += kAnswerLen;
    }
    return p;
}

void dns_task(void *)
{
    const int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(kTag, "socket failed: errno %d", errno);
        vTaskDelete(nullptr);
        return;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kDnsPort);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        ESP_LOGE(kTag, "bind failed: errno %d", errno);
        close(sock);
        vTaskDelete(nullptr);
        return;
    }

    uint8_t buf[kMaxPacket];
    for (;;) {
        sockaddr_in from{};
        socklen_t from_len = sizeof(from);
        const int len = recvfrom(sock, buf, sizeof(buf), 0, reinterpret_cast<sockaddr *>(&from), &from_len);
        if (len <= 0 || !s_active.load()) {
            continue;
        }
        const size_t out = build_response(buf, static_cast<size_t>(len));
        if (out > 0) {
            sendto(sock, buf, out, 0, reinterpret_cast<sockaddr *>(&from), from_len);
        }
    }
}

}  // namespace

esp_err_t dns_server_start()
{
    if (s_started) {
        return ESP_OK;
    }
    if (xTaskCreate(dns_task, "dns_portal", 3072, nullptr, 4, nullptr) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    s_started = true;
    return ESP_OK;
}

void dns_server_set_active(bool active, esp_ip4_addr_t answer)
{
    s_answer.store(answer.addr);
    s_active.store(active);
}

}  // namespace net
