#include "utils.h"
#include <ldap.h>
#include <stdbool.h>
#include <sys/time.h>
static int escape_rdn(const char *src, char *dst, size_t dst_size) {
    if (!src) { return -1; }
    size_t written = 0;
    for (size_t i = 0; src[i] != '\0'; i++) {
        unsigned char c = (unsigned char)src[i];
        bool is_first = (i == 0);
        bool is_last  = (src[i + 1] == '\0');
        bool need_escape = (
            c == ',' || c == '+' || c == '"' || c == '\\' ||
            c == '<' || c == '>' || c == ';' || c == '='  ||
            (is_first && (c == ' ' || c == '#')) ||
            (is_last  && c == ' ')
        );
        if (need_escape) {
            if (dst && written + 1 < dst_size) { dst[written] = '\\'; }
            written++;
        }
        if (dst && written + 1 < dst_size) { dst[written] = (char)c; }
        written++;
    }
    if (dst && dst_size > 0) {
        size_t term_idx = (written < dst_size) ? written : (dst_size - 1);
        dst[term_idx] = '\0';
    }
    return (int)written;
}
bool ldap_login(const char *srv_url, const char *base_dn, const char *uid_attr, const char *username, const char *password) {
    if (!srv_url || !base_dn || !uid_attr || !username || !password || username[0] == '\0' || password[0] == '\0') { return false; }
    bool authenticated = false;
    char safe_rdn[128], bind_dn[512];
    /* Escape user input for DN */
    if (escape_rdn(username, safe_rdn, sizeof(safe_rdn)) <= 0) { goto cleanup; }
    log_debug("safe rdn [%s]", safe_rdn);
    /* Format bind_dn: "<uid_attr>=<safe_rdn>,<base_dn>" */
    int __w = snprintf(bind_dn, sizeof(bind_dn), "%s=%s,%s", uid_attr, safe_rdn, base_dn);
    if (__w <= 0 || (size_t)__w >= sizeof(bind_dn)) { log_error("bind_dn too short"); }
    log_debug("bind_dn [%s]", bind_dn);
   /* 3. Initialize LDAP handle and enforce LDAPv3 + network timeout */
    LDAP *ld = NULL;
    int rc = ldap_initialize(&ld, srv_url);
    if (rc != LDAP_SUCCESS) {
        log_error("ldap_initialize failed: %s\n", ldap_err2string(rc));
        goto cleanup;
    }
    int version = LDAP_VERSION3;
    ldap_set_option(ld, LDAP_OPT_PROTOCOL_VERSION, &version);
    struct timeval net_timeout = { .tv_sec = 5, .tv_usec = 0 };
    ldap_set_option(ld, LDAP_OPT_NETWORK_TIMEOUT, &net_timeout);
    /* 4. Perform synchronous simple bind */
    struct berval cred = { .bv_val = (char *)password, .bv_len = strlen(password) };
    if ((rc = ldap_sasl_bind_s(ld, bind_dn, LDAP_SASL_SIMPLE, &cred, NULL, NULL, NULL)) != LDAP_SUCCESS) {
        log_error("LDAP bind failed for %s: %s\n", bind_dn, ldap_err2string(rc));
        goto cleanup;
    }
    authenticated = true;
cleanup:
    if (ld) ldap_unbind_ext_s(ld, NULL, NULL);
    return authenticated;
}
