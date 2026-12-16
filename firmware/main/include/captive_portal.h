#ifndef YANKIVO_CAPTIVE_PORTAL_H
#define YANKIVO_CAPTIVE_PORTAL_H

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Minimal UDP/53 DNS responder used while the setup AP is active. It answers
 * single-question IN/A queries with 192.168.4.1 through the host-testable
 * ykv_dns_build_response() builder and ignores unsupported datagrams. */
esp_err_t captive_portal_start(void);
void captive_portal_stop(void);

#ifdef __cplusplus
}
#endif
#endif
