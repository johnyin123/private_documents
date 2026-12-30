#!/usr/bin/env bash
set -o nounset -o pipefail -o errexit
readonly DIRNAME="$(readlink -f "$(dirname "$0")")"
for icon in $(grep -o "\-\-Icon\-[^:]*" ${DIRNAME}/ui/css/content.css); do
    fn="${icon#--Icon-}"
    [ -e ${fn}.svg ] || [ -e ${fn}.png ] || {
        echo "dump ICON: ${icon} -> ${fn}"
        sed -n "s/\s*${icon}\s*:\s*url\s*[^;]*;base64,\([^\"]*\)\".*/\1/p" ${DIRNAME}/ui/css/content.css | base64 -d > ${fn}
        mv ${fn} ${fn}.$(file --brief --extension ${fn})
        continue
    }
    echo "update ICON: ${fn} -> ${icon}"
    mime=$(file -b --mime-type ${fn}*)
    base64 -w0 ${fn}* | {
        tmp=$(mktemp);
        printf '%s: url("data:%s;base64,' "${icon}" "${mime}" > "${tmp}";
        cat >> "${tmp}";
        printf '");\n' >> "${tmp}";
        sed -i -e "/${icon}\s*:.*;/{r ${tmp}" -e "d}" ${DIRNAME}/ui/css/content.css;
        rm -f "${tmp}";
    }
done
