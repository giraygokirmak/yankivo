#include "captive_portal.h"
#include "provisioning.h"
#include "uart_bridge.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

#include <errno.h>
#include <string.h>
#include <sys/time.h>

#define CAPTIVE_DNS_PORT 53U
#define CAPTIVE_DNS_QUERY_MAX 512U

static volatile bool s_running;
static TaskHandle_t s_task;

static const uint8_t kPortalIp[4] = {192U, 168U, 4U, 1U};

static void dns_task(void *argument)
{
    (void)argument;
    const int socket_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_fd < 0) {
        uart_bridge_logf("Captive DNS unavailable: socket %d", errno);
        s_running = false;
        s_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    int reuse = 1;
    (void)setsockopt(socket_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    struct timeval timeout;
    timeout.tv_sec = 0;
    timeout.tv_usec = 250000;
    (void)setsockopt(socket_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(CAPTIVE_DNS_PORT);
    address.sin_addr.s_addr = 0U;
    if (bind(socket_fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        uart_bridge_logf("Captive DNS bind failed: %d", errno);
        (void)close(socket_fd);
        s_running = false;
        s_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    uint8_t query[CAPTIVE_DNS_QUERY_MAX];
    uint8_t response[CAPTIVE_DNS_QUERY_MAX + 16U];
    while (s_running) {
        struct sockaddr_in client;
        socklen_t client_length = sizeof(client);
        const ssize_t received = recvfrom(socket_fd, query, sizeof(query), 0,
                                          (struct sockaddr *)&client, &client_length);
        if (received <= 0) continue;
        const size_t reply_length = ykv_dns_build_response(
            query, (size_t)received, kPortalIp, response, sizeof(response));
        if (reply_length > 0U) {
            (void)sendto(socket_fd, response, reply_length, 0,
                         (struct sockaddr *)&client, client_length);
        }
    }
    (void)close(socket_fd);
    s_task = NULL;
    vTaskDelete(NULL);
}

esp_err_t captive_portal_start(void)
{
    if (s_running) return ESP_OK;
    s_running = true;
    if (xTaskCreate(dns_task, "captive_dns", 3072U, NULL, 4U, &s_task) != pdPASS) {
        s_running = false;
        s_task = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void captive_portal_stop(void)
{
    s_running = false;
}
