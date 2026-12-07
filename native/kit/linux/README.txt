Commanders Online for Linux (x86_64)

Start CommandersOnline in this folder: double-click it in a file manager, or run ./CommandersOnline in a terminal.

What it needs:
- Command & Conquer: Generals - Zero Hour from Steam, started once from Steam so that it has run under Proton.
  Commanders Online runs its engine with the Proton that Steam runs Zero Hour with, in the same prefix.
- A desktop with X11 or Wayland and glibc 2.35 or newer: Ubuntu 22.04, Debian 12, Fedora 36, SteamOS 3 or newer.

Where it keeps things:
- The settings of the game: CommandersOnlineData in the folder of Zero Hour.
- The patch, the engine and the sign-in: ~/.local/share/CommandersOnline.

usr/ holds the shell and the libraries it was built with: WebKitGTK, GTK, GLib, libsoup and what they need, under the
LGPL and other free licenses. usr/share/doc/PACKAGES.txt names their Ubuntu 22.04 packages and versions, whose sources
are those of Ubuntu; usr/share/doc/<package>/copyright has each license.
