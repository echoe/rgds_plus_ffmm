#!/bin/bash
# FFMM - PortMaster-style launcher. Runs on BananaOS (Anbernic RG DS / RG DS Plus) and on other
# PortMaster firmwares / desktop Linux. Put this file in roms/ports/ next to the ffmm/ folder.
# Everything it prints goes to ffmm/log.txt - send that file if something misbehaves.
#
# The app scales itself into whatever window it gets (letterboxed, touch follows), and on a single
# screen it picks side-by-side or stacked from the screen shape. So no per-device setup is needed.
#
# DISPLAY (FV_VIDEO): default is "panels" on BananaOS and "auto" everywhere else.
#   panels  BananaOS's two-panel SDL: one 2048x768 window over both panels.
#           REQUIRES SDL_VIDEODRIVER=evdev (set below): SDL_BANANA_PANELS is only honoured by the
#           dummy/offscreen drivers, evdev reuses the dummy framebuffer and enables evdev input.
#           Leaving SDL_VIDEODRIVER unset makes SDL pick kmsdrm, which ignores SDL_BANANA_PANELS.
#   evdev   alias for panels (kept for compatibility). CPU-drawn, one window over both panels.
#   bottom  BananaOS only, single-screen: one kmsdrm window on the BOTTOM (touch) panel only,
#           top panel dark until exit. Alias: single. Or set FV_SINGLE=1.
#   kmsdrm  SDL_VIDEODRIVER=kmsdrm (raw DRM; fails if a compositor such as Sway already owns the screen)
#   wayland SDL_VIDEODRIVER=wayland (Rocknix/Sway etc.)
#   auto    leave SDL alone, fullscreen. The APP counts the displays SDL reports: 2+ -> one fullscreen window per
#           display (top screen on one, touch screen on the other); 1 -> single-screen GUI (touch screen only,
#           scaled to fill the display).                                  (default off BananaOS, so also Rocknix)
# Other knobs: FV_LAYOUT=side|stack|auto   FV_FULLSCREEN=0 (use a window, handy on a desktop)
#              FV_PANELS=side|stack  FV_RENDER=software|opengles2  FV_DEBUG=1  FV_BOTTOM_HOOK=1
#              FV_SWAP_AB=1  FV_SWAP_XY=1   (flip face buttons if A/B or X/Y feel mirrored)
#              FV_DUAL=1        force two windows (needs 2 displays; falls back to single if SDL sees only 1)
#              FV_SINGLE=1      force the single-screen GUI (touch screen only) on the display below
#              FV_BOTTOM_DISPLAY=N / FV_TOP_DISPLAY=N   which SDL display index holds the touch / top screen
#                               (default: touch=1, top=0 when there are 2+ displays; 0 when there is one).
#                               If the screens come out swapped on a dual-screen device, set FV_BOTTOM_DISPLAY=0.
#              FV_SAVE=<file>   slot 1's save file (default: ffmm/ffmm.sav). Slots 2-12 sit beside it as
#                               ffmm.2.sav ... ffmm.12.sav; the slot used last is loaded at start
#              FV_AUTOSAVE=1    also save to the current slot when the app exits
#              FV_REC_DIR=<dir> where recordings go (default: ffmm/recordings/rec001.wav, rec002.wav, ...)
# For a single-screen port on BananaOS: edit the default below to
#   FV_VIDEO=${FV_VIDEO:-bottom}
# or export FV_VIDEO=bottom / FV_SINGLE=1 in the environment.

HERE="$(cd "$(dirname "$0")" && pwd)"
GAMEDIR="$HERE/ffmm"
cd "$GAMEDIR" || exit 1
> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1
echo "== ffmm launcher $(date) =="

# --- which system is this? ---------------------------------------------------------------------
BANANA=0
if [ -f /usr/libexec/banana/one-panel ] || grep -qis banana /etc/os-release 2>/dev/null; then BANANA=1; fi
ROCKNIX=0
if grep -qis rocknix /etc/os-release 2>/dev/null; then ROCKNIX=1; fi
echo "BananaOS: $BANANA   Rocknix: $ROCKNIX   machine: $(uname -m)"
# Log what the OS exposes, so "second screen not found" can be diagnosed from log.txt. (Only informational:
# the app asks SDL for the real display count.)
[ -z "$SWAYSOCK" ] && SWAYSOCK="$(ls /run/user/*/sway-ipc.*.sock 2>/dev/null | head -1)"
[ -n "$SWAYSOCK" ] && export SWAYSOCK
if [ -n "$SWAYSOCK" ] && command -v swaymsg >/dev/null 2>&1; then
  echo "sway outputs: $(swaymsg -t get_outputs -r 2>/dev/null | grep -c '"active": *true') active"
  swaymsg -t get_outputs -r 2>/dev/null | grep -E '"name"|"active"|"width"|"height"' | tr -d ' \n' | sed 's/"name"/\n  "name"/g'; echo
fi
for s in /sys/class/drm/card*-*/status; do [ -f "$s" ] && echo "drm $(basename "$(dirname "$s")"): $(cat "$s")"; done

# --- PortMaster (optional: only used for its pad mapping and pm_finish) ------------------------
XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
controlfolder=""
for d in /opt/system/Tools/PortMaster /opt/tools/PortMaster "$XDG_DATA_HOME/PortMaster" \
         "$HERE/PortMaster" /data/roms/ports/PortMaster /roms/ports/PortMaster \
         /storage/roms/ports/PortMaster /userdata/roms/ports/PortMaster; do
  [ -f "$d/control.txt" ] && { controlfolder="$d"; break; }
done
if [ -n "$controlfolder" ]; then
  echo "PortMaster: $controlfolder"
  source "$controlfolder/control.txt"
  [ -f "$controlfolder/mod_${CFW_NAME}.txt" ] && source "$controlfolder/mod_${CFW_NAME}.txt"
  type get_controls >/dev/null 2>&1 && get_controls
else
  echo "PortMaster: not found (fine, running standalone)"
fi

# --- controller mapping ------------------------------------------------------------------------
# Use a mapping next to the app, or borrow the one GBA DS / Super Metroid DS ship for the RG DS's
# built-in controls. Elsewhere PortMaster's own mapping (below) or SDL's built-in database applies.
for f in "$GAMEDIR/gamecontrollerdb.txt" "$HERE/gba-ds/gamecontrollerdb.txt" \
         "$HERE/super-metroid-ds/gamecontrollerdb.txt" "${controlfolder:+$controlfolder/gamecontrollerdb.txt}"; do
  [ -n "$f" ] && [ -f "$f" ] && { export FV_GCDB="$f"; break; }
done
echo "controller db: ${FV_GCDB:-none found}"
# PortMaster's own mapping, only if it is a sane size (an oversized variable stops processes starting)
if [ -n "$sdl_controllerconfig" ] && [ "${#sdl_controllerconfig}" -lt 4096 ]; then
  export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
fi

# --- video -------------------------------------------------------------------------------------
if [ "$BANANA" = 1 ]; then FV_VIDEO=${FV_VIDEO:-panels}; else FV_VIDEO=${FV_VIDEO:-auto}; fi
# Single-screen app? FV_SINGLE=1 forces FV_VIDEO=bottom (BananaOS) / fullscreen auto (elsewhere).
FV_SINGLE=${FV_SINGLE:-0}
case "$FV_VIDEO" in bottom|single) FV_SINGLE=1 ;; esac
[ "$FV_SINGLE" = 1 ] && FV_VIDEO=bottom
# The CPU renderer is what BananaOS needs; elsewhere let SDL pick (the app falls back to software itself)
if [ -n "$FV_RENDER" ]; then export SDL_RENDER_DRIVER="$FV_RENDER"
elif [ "$BANANA" = 1 ]; then export SDL_RENDER_DRIVER=software; fi

FV_ARGS=""
case "$FV_VIDEO" in
  panels) if [ "$BANANA" = 1 ]; then
            # CRITICAL: evdev, not dummy and not unset (see header). evdev reuses the dummy
            # framebuffer that honours SDL_BANANA_PANELS, and is the name that enables SDL's
            # evdev input scan on BananaOS (no udev). Unset -> kmsdrm ignores SDL_BANANA_PANELS.
            export SDL_VIDEODRIVER=evdev
            export SDL_BANANA_PANELS="${FV_PANELS:-side}"
            FV_ARGS="--native"
          else echo "FV_VIDEO=panels only works on BananaOS, using auto"; FV_ARGS="--fullscreen --auto"; fi ;;
  evdev)  if [ "$BANANA" = 1 ]; then
            # Same driver+panels as "panels" (alias). SDL_BANANA_PANELS is required here too,
            # otherwise the dummy/evdev driver reports a plain 1024x768 display that goes nowhere.
            export SDL_VIDEODRIVER=evdev
            export SDL_BANANA_PANELS="${FV_PANELS:-side}"
            FV_ARGS="--native"
          else echo "FV_VIDEO=evdev only works on BananaOS, using auto"; FV_ARGS="--fullscreen --auto"; fi ;;
  bottom) if [ "$BANANA" = 1 ]; then
            # Single screen on the bottom (touch) panel only. kmsdrm = one window per panel;
            # without SDL_KMSDRM_FIRST the bottom panel is display 0, so --fullscreen lands there.
            # SDL_BANANA_PANELS cannot do this: it always requires and drives both panels.
            export SDL_VIDEODRIVER=kmsdrm
            unset SDL_BANANA_PANELS
            unset SDL_KMSDRM_FIRST
            # --single = draw ONLY the touch GUI (scaled to fill the panel); the bottom panel is display 0 here
            export FV_BOTTOM_DISPLAY="${FV_BOTTOM_DISPLAY:-0}"
            FV_ARGS="--fullscreen --single"
          else echo "FV_VIDEO=bottom: single-screen GUI on this system's display ${FV_BOTTOM_DISPLAY:-(auto)}"; FV_ARGS="--fullscreen --single"; fi ;;
  kmsdrm) export SDL_VIDEODRIVER=kmsdrm; unset SDL_BANANA_PANELS; FV_ARGS="--fullscreen --auto" ;;
  wayland) export SDL_VIDEODRIVER=wayland; unset SDL_BANANA_PANELS; FV_ARGS="--fullscreen --auto" ;;
  auto)   FV_ARGS="--fullscreen --auto" ;;
  *)      echo "unknown FV_VIDEO=$FV_VIDEO, using auto"; FV_ARGS="--fullscreen --auto" ;;
esac
# a desktop usually wants a window rather than fullscreen
[ "${FV_FULLSCREEN:-1}" = 0 ] && FV_ARGS="${FV_ARGS/--fullscreen/}"
# FV_DUAL=1 forces two windows instead of letting the app decide from the display count
[ "${FV_DUAL:-0}" = 1 ] && [ "$FV_SINGLE" != 1 ] && FV_ARGS="${FV_ARGS/--auto/--dual}"
# A single panel should not be split side/stack; ignore FV_LAYOUT in bottom mode.
if [ "$FV_SINGLE" = 1 ]; then
  [ "${FV_LAYOUT:-auto}" != auto ] && echo "FV_LAYOUT=${FV_LAYOUT} ignored for FV_VIDEO=bottom (single panel)"
else
  case "${FV_LAYOUT:-auto}" in side) FV_ARGS="$FV_ARGS --side" ;; stack) FV_ARGS="$FV_ARGS --stack" ;; esac
fi
[ "${FV_DEBUG:-0}" = 1 ] && export SDL_BANANA_TRACE=1
echo "video mode: $FV_VIDEO single=$FV_SINGLE args: $FV_ARGS SDL_BANANA_PANELS=${SDL_BANANA_PANELS:-} SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-unset} SDL_KMSDRM_FIRST=${SDL_KMSDRM_FIRST:-unset} SDL_RENDER_DRIVER=${SDL_RENDER_DRIVER:-}"

# --- panels on BananaOS ------------------------------------------------------------------------
if [ "$BANANA" = 1 ] && [ -f /usr/libexec/banana/one-panel ]; then
  export FV_BOTTOM_HOOK=1
  . /usr/libexec/banana/one-panel
  if [ "$FV_SINGLE" = 1 ]; then
    # Single-screen: keep the BOTTOM panel, dark the TOP until EXIT.
    # one_panel_dark <panel-to-keep> sets a trap that restores on exit - do NOT call
    # one_panel_restore here, or the top panel lights up again. (The dual-screen path below
    # does the opposite: one_panel_dark top, then an immediate restore with no trap.)
    # This is the same bl_power/panel-off mechanism bananad uses [see BananaOS app guide].
    one_panel_dark bottom || echo "warning: one_panel_dark bottom failed (top panel may stay lit)"
    echo "bottom-only: top panel dark, bottom panel on (restored on exit)"
  else
    # Dual-screen: this uses both panels, so make sure the bottom one is ON.
    # Do NOT leave one_panel_dark active (that is for one-screen ports:
    # it keeps the bottom backlight off until EXIT).
    one_panel_dark top     # locate the bottom backlight...
    one_panel_restore      # ...and immediately turn it back on (no trap!)
  fi
fi

# --- run ---------------------------------------------------------------------------------------
if [ ! -f ./ffmm ]; then echo "ffmm binary missing in $GAMEDIR"; exit 1; fi
${ESUDO:-} chmod +x ./ffmm 2>/dev/null
./ffmm $FV_ARGS "$@"
rc=$?
echo "ffmm exited with $rc"
[ -n "$controlfolder" ] && type pm_finish >/dev/null 2>&1 && pm_finish
exit $rc
