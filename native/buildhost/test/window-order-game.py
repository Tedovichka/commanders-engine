#!/usr/bin/env python3
# The game's window for window-order.sh: a fullscreen window of X11 as the engine's under Proton's Wine (titled Commanders
# Online by the engine, of Proton's class steam_proton), which takes the front as it opens. It ends after its seconds.
#   window-order-game.py <seconds>
import sys
import gi
gi.require_version('Gtk', '3.0')
from gi.repository import GLib, Gtk

GLib.set_prgname('steam_proton')
window = Gtk.Window(title='Commanders Online')
window.connect('destroy', Gtk.main_quit)
window.show_all()
window.fullscreen()
window.present()
GLib.timeout_add_seconds(int(sys.argv[1]) if len(sys.argv) > 1 else 30, Gtk.main_quit)
Gtk.main()
