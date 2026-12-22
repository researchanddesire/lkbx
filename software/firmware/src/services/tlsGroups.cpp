// The order in which the box offers its key exchange groups. mbedTLS lists
// the largest first, and the dashboard takes the first group it is offered:
// every HTTPS request then worked out its keys on P-521, which took the
// processor about 0.45 s longer than P-256 does (rig units, 2026-12-22: 1.0 s
// a request before, 0.55 s now). The broker picks P-256 itself.
//
// The build wraps the function that hands mbedTLS its list (the --wrap flag in
// platformio.ini), so this holds for every secure connection. P-256 comes
// first and all other groups stay on offer behind it: a server that asks for a
// larger one still gets it, and which certificates the box accepts does not
// change.
#ifdef ESP_PLATFORM

#include <esp_log.h>
#include <mbedtls/ecp.h>

#include "utils/tlsGroupOrder.h"

extern "C" {

const mbedtls_ecp_group_id *__real_mbedtls_ecp_grp_id_list(void);

const mbedtls_ecp_group_id *__wrap_mbedtls_ecp_grp_id_list(void) {
    // Room for every group there is and the end mark: the ids run from the end
    // mark (0) to X448. MBEDTLS_ECP_DP_MAX is too small, because mbedTLS
    // counts neither X448 nor the end mark in it.
    static mbedtls_ecp_group_id groups[MBEDTLS_ECP_DP_CURVE448 + 1];
    static const bool ordered = [] {
        if (tlsGroups::preferFirst(__real_mbedtls_ecp_grp_id_list(),
                                   MBEDTLS_ECP_DP_SECP256R1,
                                   MBEDTLS_ECP_DP_NONE, groups))
            return true;
        ESP_LOGW("TlsGroups", "Too many key exchange groups; order unchanged");
        return false;
    }();
    return ordered ? groups : __real_mbedtls_ecp_grp_id_list();
}

}  // extern "C"

#endif  // ESP_PLATFORM
