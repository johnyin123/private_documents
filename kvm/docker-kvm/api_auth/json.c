#include <stdbool.h>
#include <stddef.h>
#include <string.h>
static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}
static const char *read_str(const char *p, char *dst, size_t max) {
    if (*p++ != '"') return NULL;
    size_t n = 0;
    while (*p && *p != '"') {
        unsigned char c = (unsigned char)*p++;
        if (c < 0x20) return NULL; /* Unescaped control chars forbidden by RFC 8259 */
        if (c == '\\') {
            switch (*p++) {
                case '"':  c = '"';  break;
                case '\\': c = '\\'; break;
                case '/':  c = '/';  break;
                case 'b':  c = '\b'; break;
                case 'f':  c = '\f'; break;
                case 'n':  c = '\n'; break;
                case 'r':  c = '\r'; break;
                case 't':  c = '\t'; break;
                default:   return NULL; /* Reject unsupported escapes (\u, NUL, etc.) */
            }
        }
        if (n + 1 >= max) return NULL;
        dst[n++] = (char)c;
    }
    if (*p != '"') return NULL;
    dst[n] = '\0';
    return p + 1;
}
bool parse_login_json(const char *json, char *user, size_t user_sz, char *pass, size_t pass_sz) {
    if (!json || !user || !pass || user_sz < 2 || pass_sz < 2) { return false; }
    bool has_user = false, has_pass = false;
    const char *p = skip_ws(json);
    if (*p != '{') { return false; }
    p = skip_ws(p + 1);
    while (*p) {
        char key[16];
        if (!(p = read_str(p, key, sizeof(key))))  { return false; }
        if (*(p = skip_ws(p)) != ':')  { return false; }
        p = skip_ws(p + 1);
        if (strcmp(key, "username") == 0 && !has_user) {
            if (!(p = read_str(p, user, user_sz)) || !user[0])  { return false; }
            has_user = true;
        } else if (strcmp(key, "password") == 0 && !has_pass) {
            if (!(p = read_str(p, pass, pass_sz)) || !pass[0])  { return false; }
            has_pass = true;
        } else { return false; }
        p = skip_ws(p);
        if (*p == '}') { return (*skip_ws(p + 1) == '\0') && has_user && has_pass; }
        if (*p != ',') { return false; }
        p = skip_ws(p + 1);
    }
    return false;
}
