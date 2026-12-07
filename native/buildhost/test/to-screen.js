// Moves the windows of the app to the output whose top is at the given y (the wide output at 0,531).
const want = workspace.screens.find((o) => o.geometry.y === TARGET_Y);
if (want) {
    for (const w of workspace.windowList()) {
        if (w.caption.indexOf("Commanders Online") >= 0 && w.output !== want) {
            workspace.sendClientToScreen(w, want);
            print("moved " + w.caption + " to " + want.name);
        }
    }
} else {
    print("no output at y " + TARGET_Y);
}
