// The app's own window (not the game's window of Wine, which follows it) out of the whole screen at a size, or back over
// the whole screen: FULL, WIDTH and HEIGHT are filled in by desktop-session.sh (its command "size").
for (const w of workspace.windowList()) {
    const kind = String(w.resourceClass) + " " + String(w.resourceName);
    if (w.caption.indexOf("Commanders Online") >= 0 && /commanders-online|commandersonline/i.test(kind)) {
        if (FULL) {
            w.fullScreen = true;
        } else {
            w.fullScreen = false;
            const o = w.output.geometry;
            w.frameGeometry = { x: o.x + 120, y: o.y + 80, width: WIDTH, height: HEIGHT };
        }
        print("the app's window " + w.caption + (FULL ? " over the whole screen" : " at WIDTHxHEIGHT"));
    }
}
