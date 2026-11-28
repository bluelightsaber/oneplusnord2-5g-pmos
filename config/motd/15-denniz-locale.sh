# /etc/profile.d/15-denniz-locale.sh: 10locale-pmos.sh sources /etc/locale.conf without exporting it, so
# programs started from a login shell (btop: "No UTF-8 locale detected") never see LANG. Export it.
[ -n "${LANG:-}" ] || LANG=C.UTF-8
export LANG
