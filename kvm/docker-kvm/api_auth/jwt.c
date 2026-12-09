#include "utils.h"
#include <jwt.h>
/* --- RS256 Token Signing --- */
bool sign_jwt_rs256(const char *name, unsigned int expire_sec, const unsigned char *pri_key, int pri_len, char *token, size_t len) {
    bool valid = false;
    jwt_t *jwt = NULL;
    if (jwt_new(&jwt) != 0) { return false; }
    time_t now = time(NULL);
    if (now == (time_t)-1) { return false; }
    if (jwt_add_grant(jwt, "username", name) != 0 ||
        jwt_add_grant_int(jwt, "iat", (long)now) != 0 ||
        jwt_add_grant_int(jwt, "exp", (long)(now + expire_sec)) != 0 ||
        jwt_set_alg(jwt, JWT_ALG_RS256, pri_key, pri_len) != 0) { goto cleanup; }
    char *str = jwt_encode_str(jwt);
    int written = snprintf(token, len, "%s", str);
    jwt_free_str(str);
    if (written > 0 && (size_t)written < len) { valid = true; }
cleanup:
    if (jwt) jwt_free(jwt);
    return valid;
}
bool verify_jwt_rs256(const char *token, const unsigned char *pub_key, int pub_len, char *user, size_t len) {
    if (!token || token[0] == '\0' || !pub_key || pub_len <= 0 ) { return false; }
    jwt_t *jwt = NULL;
    jwt_valid_t *jwt_valid = NULL;
    bool valid = false;
    /* 1. Decode and verify RSA signature */
    if (jwt_decode(&jwt, token, pub_key, pub_len) != 0 || !jwt) { log_error("jwt_decode"); goto cleanup; }
    /* 2. Configure validation rules: require RS256 and check exp/nbf against now */
    time_t now = time(NULL);
    if (now == (time_t)-1 || jwt_valid_new(&jwt_valid, JWT_ALG_RS256) != 0) { log_error("time"); goto cleanup; }
    jwt_valid_set_now(jwt_valid, now);
    jwt_valid_set_headers(jwt_valid, 1); /* Enforce exact alg match in JWT header */
    if (jwt_validate(jwt, jwt_valid) != JWT_VALIDATION_SUCCESS) { log_error("jwt_validate"); goto cleanup; }
    /* 3. Extract "username" claim into caller stack buffer */
    const char *username = jwt_get_grant(jwt, "username");
    if (!username || username[0] == '\0') { log_error("username"); goto cleanup; }
    int written = snprintf(user, len, "%s", username);
    if (written > 0 && (size_t)written < len) { valid = true; }
cleanup:
    if (jwt_valid) jwt_valid_free(jwt_valid);
    if (jwt) jwt_free(jwt);
    return valid;
}
