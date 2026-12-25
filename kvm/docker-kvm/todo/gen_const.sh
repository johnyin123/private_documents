#!/usr/bin/env bash
set -o nounset -o pipefail -o errexit

name="${1:? mapname}"
cat <<EOF
======================const.h========================
#define S_${name^^}(X) \\
    X(NA,       E_${name^^}_NA) \\
    X(msg ok,   E_${name^^}_1)
extern const size_t ${name,,}_map_len;
extern const char  *${name,,}_map[];
#define ${name^^}_STR(c) (const char *)code2ptr((c), (const void **)${name,,}_map, ${name,,}_map_len, "NA")
#define ${name^^}_CODE(s, len)  str2code((s), (len), (const void **)${name,,}_map, ${name,,}_map_len, E_${name^^}_NA)
#define _ITEM(n, c)   c,
enum ${name,,}_t { S_${name^^}(_ITEM) };
#undef _ITEM
======================const.c========================
#define _ITEM(n, c)   [c] = #n,
const char  *${name,,}_map[] = { S_${name^^}(_ITEM) };
const size_t ${name,,}_map_len = ARRAY_LEN(${name,,}_map);
#undef _ITEM
EOF
