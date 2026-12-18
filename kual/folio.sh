#!/bin/sh
# Folio launcher for the Kindle 4 (non-touch), started from KUAL.
# Pauses the Kindle UI, runs Folio, then hands the screen back.

FOLIO_DIR="/mnt/us/extensions/folio"
LOG="${FOLIO_DIR}/folio.log"
PIDFILE="/tmp/folio.pid"

# Don't start twice.
if [ -f "${PIDFILE}" ] && kill -0 "$(cat "${PIDFILE}")" 2>/dev/null; then
	exit 0
fi

resume_kindle() {
	rm -f "${PIDFILE}"
	killall -CONT volumd 2>/dev/null
	killall -CONT cvm 2>/dev/null
	lipc-set-prop com.lab126.powerd preventScreenSaver 0 2>/dev/null
	# Nudge the Kindle UI into redrawing itself (opens and closes its menu).
	echo 'send 139' >/proc/keypad 2>/dev/null
	echo 'send 139' >/proc/keypad 2>/dev/null
}

# Whatever happens, give the Kindle back its screen.
trap resume_kindle EXIT
trap 'exit 0' TERM INT HUP

echo "--- $(date) ---" >>"${LOG}"

# Keep the screensaver from kicking in while reading, pause USB storage
# handling and the Kindle's own UI (Java "cvm") so it doesn't draw over us.
lipc-set-prop com.lab126.powerd preventScreenSaver 1 2>/dev/null
killall -STOP volumd 2>/dev/null
killall -STOP cvm 2>/dev/null
# Give the KUAL menu a moment to settle before we take over the screen.
usleep 300000 2>/dev/null || sleep 1

echo $$ >"${PIDFILE}"
"${FOLIO_DIR}/bin/folio" "${FOLIO_DIR}" >>"${LOG}" 2>&1
echo "folio exited with status $?" >>"${LOG}"

# Keep the log small.
if [ "$(wc -c <"${LOG}")" -gt 65536 ]; then
	tail -c 32768 "${LOG}" >"${LOG}.tmp" && mv "${LOG}.tmp" "${LOG}"
fi
exit 0
