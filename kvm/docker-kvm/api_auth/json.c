#include "api_auth.h"
#include "json_utils.h"
#define CFG_JSON_TYPE_MAP(X)     \
    X(STR, username, "username") \
    X(STR, password, "password")
bool parse_login_json(const char *js, size_t js_len, struct user_t *ret) {
    if (!js || !js_len || !ret) { return false; }
    *ret = (struct user_t){0};
    jsmntok_t tokens[10];
    jsmn_parser parser;
    jsmn_init(&parser);
    int tok_cnt = jsmn_parse(&parser, js, js_len, tokens, ARRAY_LEN(tokens));
    if (tok_cnt < 1 || tokens[0].type != JSMN_OBJECT) { return false; }
    for (int i = 1; i + 1 < tok_cnt; i = skip_token(tokens, tok_cnt, i + 1)) {
        if (tokens[i].type != JSMN_STRING) { return false; }
        bool ok = true;
        if (0) {}
        #define X(kind, name, key) \
            else if (tok_eq(js, &tokens[i], key)) ok = CALL_##kind(js, &tokens[i + 1], ret->name);
        CFG_JSON_TYPE_MAP(X)
        #undef X
        if (!ok) { return false; }
    }
    return true;
}
