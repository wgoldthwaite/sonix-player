#!/usr/bin/env bash
# Run Sonix Player in a desktop window as a HiBy R1, using the music on the
# real card read-only.
#
#   ./sim.sh            rebuild what changed, then run
#   ./sim.sh --no-build run the binary as it is
#   ./sim.sh --fresh    forget the simulator's settings and library first
#   ./sim.sh --watch    keep running; rebuild and reopen on every code or
#                       asset change
#   ./sim.sh --shot F   run without a window, save a screenshot to F, quit
#   ./sim.sh --script F run without a window, play the script F, quit. One
#                       command a line: the finger's (tap X Y, press X Y,
#                       release, drag X1 Y1 X2 Y2 [MS], key K, hold K MS,
#                       down K, up K, wait MS; a
#                       line may hold several, split by ";"), plus
#                       "sleep S" and "shot PATH" for a screenshot
#
# Mouse = finger, drag = scroll. The R1's buttons are in a window beside the
# screen (click to press, right click to hold one down; SONIX_NO_BUTTONS=1
# leaves it out), or on the keyboard: p power, u/i volume, n play/pause, b next.
# Hold power and press play for blind mode.
#
# Everything the simulator writes (settings, library index, cover cache,
# playlists) goes to $SIM_HOME/card, never to the real card. Inside a private
# mount namespace that folder is /mnt/sd_0, as on the device, and each entry
# at the top of the real card is mounted into it read-only, so tracks keep the
# paths the device knows them by. The first run starts from a copy of the
# device's library index; the device's own copy is never written.
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$REPO/sonix-player"
SIM_HOME="${SONIX_SIM_HOME:-$HOME/.local/share/sonix-sim}"
CARD_SRC="${SONIX_CARD:-}"
DEVICE="${SONIX_DEVICE:-R1}"

build=1 fresh=0 watch=0 shot="" script=""
while [[ $# -gt 0 ]]; do
	case "$1" in
		--no-build) build=0 ;;
		--fresh) fresh=1 ;;
		--watch) watch=1 ;;
		--shot) shot="$(realpath -m "$2")"; shift ;;
		--script) script="$(realpath "$2")"; shift ;;
		-h|--help) sed -n '2,28p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
		*) echo "unknown option: $1" >&2; exit 2 ;;
	esac
	shift
done

if ((build)); then
	make -C "$SRC" host -j"$(nproc)" >/dev/null
fi

if ((fresh)); then
	rm -rf "$SIM_HOME"
fi
mkdir -p "$SIM_HOME/card/.local" "$SIM_HOME/run"

# The binary reads usr/resource relative to where it runs. Linking it to the
# packer's tree means fonts, images and strings edited there show up here
# without copying anything.
ln -sfn "$REPO/sonix-packer/assets/$DEVICE/usr" "$SIM_HOME/run/usr"

# Start on the home screen rather than on the first-boot language and clock pages.
if [[ ! -f "$SIM_HOME/device_config.ini" ]]; then
	cat >"$SIM_HOME/device_config.ini" <<-EOF
		[ui]
		language = English

		[clock]
		configured = 1
		zone = America/New_York
		zone_rule = EST5EDT,M3.2.0,M11.1.0
	EOF
fi

# A battery that is neither empty nor charging.
[[ -f "$SIM_HOME/battery_capacity" ]] || echo 80 >"$SIM_HOME/battery_capacity"
[[ -f "$SIM_HOME/battery_status" ]] || echo Discharging >"$SIM_HOME/battery_status"

# The card: the first mounted volume holding an r1.upt, unless SONIX_CARD says.
if [[ -z "$CARD_SRC" ]]; then
	for d in /run/media/"$USER"/*; do
		[[ -f "$d/r1.upt" ]] && CARD_SRC="$d" && break
	done
fi
if [[ -n "$CARD_SRC" ]]; then
	echo "music: $CARD_SRC (read-only)"
else
	echo "music: no card found -- put files in $SIM_HOME/card or plug in the R1"
fi

# Placeholders the card's entries were mounted over last time. Empty, and
# only there for the mounts, so they go before a run without the card.
if [[ -f "$SIM_HOME/placeholders" ]]; then
	while IFS= read -r name; do
		p="$SIM_HOME/card/$name"
		if [[ -d "$p" ]]; then rmdir "$p" 2>/dev/null || true
		elif [[ -f "$p" && ! -s "$p" ]]; then rm -f "$p"; fi
	done <"$SIM_HOME/placeholders"
	rm -f "$SIM_HOME/placeholders"
fi
if [[ -n "$CARD_SRC" ]]; then
	if [[ ! -f "$SIM_HOME/card/.local/library.db" && -f "$CARD_SRC/.local/library.db" ]]; then
		cp "$CARD_SRC/.local/library.db" "$SIM_HOME/card/.local/"
		echo "library: started from the device's index"
	fi
	shopt -s dotglob nullglob
	for e in "$CARD_SRC"/*; do
		name="${e##*/}"
		case "$name" in .local|.Trash-*|.Spotlight-V100|.fseventsd|._*|*.upt) continue ;; esac
		p="$SIM_HOME/card/$name"
		[[ -e "$p" ]] && continue # the simulator's own file of that name wins
		if [[ -d "$e" ]]; then mkdir "$p"; else : >"$p"; fi
		printf '%s\n' "$name" >>"$SIM_HOME/placeholders"
	done
	shopt -u dotglob nullglob
fi

export SIM_CARD="$SIM_HOME/card" SIM_HOME
export SONIX_CONFIG="$SIM_HOME/device_config.ini"
export SONIX_EBOOK_CONFIG="$SIM_HOME/ebook_config.ini"
export SONIX_BATTERY_CAPACITY="$SIM_HOME/battery_capacity"
export SONIX_BATTERY_STATUS="$SIM_HOME/battery_status"
export SONIX_NO_MOUNT=1 SONIX_NO_SYSSERVER=1
export SONIX_PANEL="${SONIX_PANEL:-480x800}"
export SONIX_LOG="$SIM_HOME/sonix.log"
# A screenshot is a one-line script.
if [[ -n "$shot" ]]; then
	script="$SIM_HOME/shot.script"
	printf 'shot %s\n' "$shot" >"$script"
fi
export SIM_BIN="$SRC/sonix_player_host" SIM_RUN="$SIM_HOME/run" CARD_SRC SCRIPT="$script" WATCH="$watch" REPO SRC DEVICE

inner='
	set -e
	if [[ -f "$SIM_HOME/placeholders" ]]; then
		while IFS= read -r name; do
			mount --bind -o ro "$CARD_SRC/$name" "$SIM_CARD/$name"
		done <"$SIM_HOME/placeholders"
	fi
	# The card where the device has it. The player checks /mnt/sd_0 to decide
	# whether the card is writable, and keeps its databases in /tmp when not.
	mount -t tmpfs none /mnt
	mkdir /mnt/sd_0
	mount --rbind "$SIM_CARD" /mnt/sd_0
	export SONIX_SD_ROOT=/mnt/sd_0
	# The screenshot and touch triggers (/tmp/sonix) of this run alone, so a
	# script never drives another simulator that is open at the same time.
	mkdir -p /tmp/sonix
	mount -t tmpfs none /tmp/sonix
	cd "$SIM_RUN"
	if [[ -z "$SCRIPT" && "$WATCH" == 0 ]]; then
		exec "$SIM_BIN"
	fi
	if [[ "$WATCH" == 1 ]]; then
		# Newest change under the sources and the resource tree, polled: no
		# inotify tools needed, and a second is quick enough to feel live.
		stamp() {
			find "$SRC/src" "$SRC/assets" "$REPO/sonix-packer/assets/$DEVICE/usr" -type f -printf "%T@\n" |
				sort -n | tail -1
		}
		trap "kill \$pid 2>/dev/null; exit 0" INT TERM
		while true; do
			"$SIM_BIN" & pid=$!
			last=$(stamp) restart=0
			while kill -0 $pid 2>/dev/null; do
				sleep 1
				now=$(stamp)
				[[ "$now" == "$last" ]] && continue
				last=$now
				echo "change seen, rebuilding..."
				if make -C "$SRC" host -j"$(nproc)" >/dev/null; then
					kill $pid; wait $pid 2>/dev/null || true
					restart=1
					echo "reopened at $(date +%T)"
				else
					echo "build failed; the window keeps the last good build"
				fi
			done
			# Closing the window yourself ends the session.
			((restart)) || exit 0
		done
	fi
	# No window: the player draws offscreen, takes the finger from
	# /tmp/sonix/touch and saves its own framebuffer, the same path as
	# volume-up + power on the device.
	SDL_VIDEODRIVER=offscreen "$SIM_BIN" & pid=$!
	sleep "${SHOT_DELAY:-4}"
	shots="$SIM_CARD/Screenshots"
	while read -r cmd rest; do
		case "$cmd" in
			""|\#*) ;;
			sleep) sleep "$rest" ;;
			shot)
				last=$(ls -t "$shots" 2>/dev/null | head -1)
				touch /tmp/sonix/shot
				new=""
				for _ in $(seq 150); do
					new=$(ls -t "$shots" 2>/dev/null | head -1)
					[[ -n "$new" && "$new" != "$last" ]] && break
					new=""
					sleep 0.1
				done
				if [[ -z "$new" ]]; then
					echo "screenshot: none taken for $rest" >&2
					continue
				fi
				sleep 0.3
				cp "$shots/$new" "$rest"
				echo "screenshot: $rest"
				;;
			*)
				# One line at a time, each played out before the next. Commands
				# that must follow each other closely share a line, split by ";".
				echo "$cmd $rest" | sed "s/ *; */\n/g" >/tmp/sonix/touch
				while [[ -e /tmp/sonix/touch ]]; do sleep 0.05; done
				sleep 0.3
				;;
		esac
	done <"$SCRIPT"
	kill "$pid"; wait "$pid" 2>/dev/null || true
'
# A private mount namespace, so the read-only mount is the simulator's alone
# and disappears with it.
exec unshare --user --map-root-user --mount bash -c "$inner"
