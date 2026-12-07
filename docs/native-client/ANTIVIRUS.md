# The Windows programs and antivirus programs

On 9 Nov 2026 VirusTotal gave the site's `CommandersOnline.exe` (sha256 `444334b6…702c`, 2,799,104 bytes) 3 detections
of 71: Google "Detected", Ikarus "Trojan.Win64.Spy", Trapmine "Suspicious.low.ml.score", and the tags `peexe`,
`overlay`, `64bits`. Nothing in it is malicious. This page says what in the file looked suspicious, what the build does
about it since then, and what only a code-signing certificate can fix.

## What looked suspicious

- **An overlay.** llvm-mingw left the COFF symbol table and its string table after the sections: 784,384 bytes that no
  section describes, which tools call an overlay. Packers and droppers hide their payload there.
- **The names in that table**, 11,532 symbols. The import library of the GUIDs of the Windows SDK comes in whole, so the
  table had 1,924 GUID names, among them `CLSID_PasswordCredentialProvider`, `CPFG_LOGON_PASSWORD`, `FOLDERID_Cookies`
  and `FOLDERID_Screenshots`, beside our own `WindowsWindow::screenshot` and the WebView2 handler of `CapturePreview`.
  To a heuristic that reads strings these are the words of a password and screen stealer. Ikarus's "Spy" most likely
  came from them.
- **Test code in the players' exe**: `--screenshot` (pictures of the page every few seconds) and `--test-script` (a
  script from a file run in the lobby page, next to the bridge that starts programs and downloads files).
- **DWARF sections** of llvm-mingw's runtime (`/4`, `/18` … `.debug_*`).
- **No version and no icon**: the resources were the manifest alone, 1,408 bytes. Programs from a real publisher name
  themselves.
- **No signature** (below).

The engine, `CommandersEngine.exe` (`generalszh.exe` of the build), had the same overlay, 2,944,512 bytes of 47,485
symbols: `cmake/debug_strip.cmake` ran `llvm-strip --strip-debug --strip-unneeded`, and llvm-strip keeps the external
symbols of a PE image. It had no resources at all.

## What the build does now

- **Stripped, with the symbols beside them.** `cmake/debug_strip.cmake` splits the debug information and the symbol
  table into `<exe>.debug`, then strips all of it (`--strip-all`), and adds no `.gnu_debuglink`: its name, longer than
  eight letters, needs a COFF string table after the sections, which is an overlay again. The shell compiles with `-g`
  for its `.debug`. The exe and its `.debug` share the linker's build id (the CodeView record of `.buildid`).
  - build-all: `shell/CommandersOnline.exe.debug`, `windows/generalszh.exe.debug`;
  - next to each kit: `<kit>.shell.debug`, `<kit>.engine.debug`, beside the game server's `<kit>.debug`;
  - an address of a stack is its offset in the module plus the image base, 0x140000000 for the shell and 0x400000 for
    the engine: `llvm-symbolizer --obj=<kit>.shell.debug 0x140001470` names `runShell`, `Shell.cpp`.
- **An icon and a version.** `resources/commanders/CommandersOnline.ico`, the site's icon (the lobby's
  `Lobby.Client/Assets`), and a VERSIONINFO: Commanders Online, version `1.0.<commits>.0`, product version
  `1.0.<commits> (<commit>)` (`cmake/commanders_version.cmake`, from the tree's `.source` or git).
  - The shell (`native/shell/src/CommandersOnline.rc`): the icon as `IDI_APPLICATION`, which webview gives its window;
    its manifest as before: asInvoker, PerMonitorV2, Windows 10 and 11.
  - The engine (`GeneralsMD/Code/Main/CommandersEngine.rc`, MinGW builds only): the icon as `IDI_ApplicationIcon` of
    the game's window, no manifest yet. One would change how Windows scales the window of the game, and asInvoker would
    turn off the redirection of its writes into protected folders; that wants a check on Windows first. No word of its
    version resource says install, setup, update or patch, which make Windows ask a 32-bit exe without a manifest for
    administrator rights.
- **Test code only in a test build.** The shell builds twice from the same sources: `CommandersOnline.exe` for the site,
  and `CommandersOnline-test.exe` with `SHELL_TEST_HOOKS`: `--screenshot`, `--test-script`, and its symbols for the
  stacks that Wine prints. The kits carry the test build in `test/`, which the lobby does not serve and deploy.sh does
  not send; the suite's `run-native.sh` and `native/buildhost/build-shell.sh` run it. The Linux shell keeps both flags.

| | before | after (build of dc18ebf6, 9 Nov 2026) |
|---|---|---|
| `CommandersOnline.exe` | 2,799,104 bytes, overlay 784,384, 11,532 symbols, resources 1,408 bytes | 1,584,128 bytes, no overlay, no symbols, icon + version + manifest |
| `CommandersEngine.exe` | 16,435,200 bytes, overlay 2,944,512, 47,485 symbols, no resources | 13,523,456 bytes, no overlay, no symbols, icon + version |
| `CommandersOnline-test.exe` | | 2,409,984 bytes, its 11,926 symbols, not on the site |

What stays and is needed: the shell downloads the engine and its own updates (WinHTTP), starts the engine
(`CreateProcessW` suspended until it is in the shell's job object, then `ResumeThread`), and waits for the shell it
replaces (`OpenProcess`). The engine reads the keyboard (DirectInput), takes screenshots and videos (F12, AVIFile) and
writes its options to the registry, as the game always did.

## What only a code-signing certificate fixes

- **SmartScreen.** Windows checks a downloaded exe (one with the mark of the web) against the reputation of its file
  hash. An unsigned file starts at zero, and every new build is a new hash: each version shows "Windows protected your
  PC" with an unknown publisher until enough people ran it. A signed file's reputation also goes to its signer, so
  later versions from the same certificate inherit it. No certificate skips the warning at once any more: EV lost that
  in 2024.
- **Smart App Control** (Windows 11, from a clean install): a file the cloud cannot vouch for runs only with a valid
  signature. Unsigned, it is blocked, with no "run anyway" for one app; the player has to turn the whole feature off.
  That holds for the engine too, which the shell starts from the player's data folder, so both exes need signing.
- **The publisher's name** in SmartScreen, UAC and the file's properties: "Unknown publisher" without a signature.
  The name is the validated legal name of the signer: a person's own name, or a registered company's.
- **Machine-learning and reputation verdicts** such as Google's and Trapmine's on VirusTotal, and the browsers'
  "not commonly downloaded": they weigh prevalence and the signer. A stripped, versioned file looks better to them, but
  an unsigned file of a few hundred downloads stays rare and unknown.

A signature does not need the files to change: it goes into the exe's security directory after the build, and with a
timestamp it stays valid after the certificate expires.

### Options (prices of Nov 2026)

- **Azure Artifact Signing** (formerly Trusted Signing), Microsoft's own service. Basic $9.99 a month: 5,000
  signatures, one certificate profile; Premium $99.99 a month. A paid Azure subscription (pay-as-you-go), billed from
  the day the account is made, even if the validation fails.
  - Individuals in the USA and Canada only; organizations in the USA, Canada, the EU and the UK.
  - Validation in a few business days: for a person, a government ID with the address and Microsoft Authenticator's
    Verified ID with a face check. The certificate names that person; no custom name.
  - The service keeps the key and renews short-lived certificates, so every signature carries its timestamp
    (`http://timestamp.acs.microsoft.com`). Signing is SignTool with Microsoft's dlib on Windows, or a client of its API,
    such as jsign, on Linux, where our builds are (to check when setting it up).
  - The cheapest, and Microsoft's recommendation outside the Store.
- **An OV certificate** from a CA (Sectigo, DigiCert, GlobalSign, SSL.com, Certum): about $150–300 a year, worldwide;
  for a company or, as "individual validation", a person. Since June 2023 the key lives on a hardware token or in the
  CA's cloud HSM (USB token by mail, or cloud signing such as eSigner or KeyLocker, some for an extra fee). The same
  SmartScreen behaviour as Artifact Signing.
- **EV**, $400 and more a year: no SmartScreen advantage since 2024. Not worth it for this.
- **SignPath Foundation** signs open-source projects for free, built on a public CI from a public repository: not while
  the repositories are private.
- **The Microsoft Store** signs MSIX packages for free, but it updates the apps itself and has rules for downloaded
  code; the shell updates itself and downloads the engine. Not without rework.

Buying a certificate is the maintainers' decision. Signing would go into build-all or the kits after the build: both exes, SHA-256 with a
timestamp.

### Without a certificate

- Every new build starts again at zero reputation, and a player with Smart App Control on cannot start the app.
- False positives can be reported to the vendors (Microsoft's WDSI submission, Ikarus, Google, Trapmine). Each report
  sends them the file, as an upload to VirusTotal publishes it: a maintainer decides that too.
