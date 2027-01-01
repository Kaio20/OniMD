# OniMD

<img src="assets/onimd-filled-background.png" alt="OniMD logo" width="160">

Customize the logo with the editable [v3 OniMD.svg](Meine%20Designs/v3%20OniMD.svg) file.

## Obsidian-inspired editing

OniMD opens in Live and remembers the editor mode, zoom, and sidebar layout. Live renders Markdown as you write. Move the caret inside formatted text or into the whitespace next to it to see both delimiters. Moving into the source prefix of a heading, quote or list reveals its marker. Edit applies Markdown formatting and keeps every Markdown marker visible. Text wraps automatically in Edit and Live. Enter a value from 320 to 2400 px under **Settings → Editor → Editor width**. New installations start in Full width. The adjacent alignment icon switches between Full width and the saved pixel width, which defaults to 960 px. New installations start at 80% editor zoom. The toolbar uses [Phosphor Regular icons](https://phosphoricons.com/).

The Outline footer shows words first and characters second. Character totals include spaces and line breaks. Toggle the footer with **Settings → Editor → Count words and characters**.

Use **Ctrl+Q** to toggle the sidebar. **Ctrl+W**, **Ctrl+E**, **Ctrl+R**, and **Ctrl+T** toggle Files, Outline, Formatting, and Writing suggestions. Click the active sidebar tool again to collapse the sidebar. The right side has the Edit/Live toggle, zoom, Undo, Redo and the OniMD and Settings menus. Press Ctrl+F or click Find. The sidebar lists matches in the current document with line numbers and a short excerpt. Click a result to select it in the editor. Enter and Shift+Enter move between results while the search field has focus. F3 and Shift+F3 also work from the editor.

Click a formatting item at the end of a line to apply it to the text already there. Headings, lists, tasks and quotes put their markers at the beginning of the line. Inline formatting wraps the existing text or the selected text. You can also select text and type the Markdown delimiter directly. For example, type `*` for italic, `**` for bold, `=` for a highlight, or `~` for strikethrough. Backticks wrap inline code, `%` wraps an Obsidian comment, and typing `[[` wraps a note title as a wiki link. Repeated presses can extend the delimiter and undo restores the original selection in one step.

Open **Writing suggestions** with the chat icon. **Completion** stays above the **Synonyms**, **Translation**, and **Spelling** buttons. Click the completion or press Tab to insert it. For the suggestions below, click a result or use Shift+Tab to highlight one and release Shift to apply it.

Select **Spelling** to mark misspellings with red wavy lines and see corrections for the word at the caret. The underlines stay visible while **Spelling** is selected, including with the sidebar closed. Selecting another writing view hides the underlines. The spelling dictionary loads when there is a word to check. The footer offers **All**, **German**, and **English**. All accepts a spelling found in either language. OniMD ships offline Hunspell dictionaries for German (Germany) and English (US), and saves the selected language and view.

The books button opens **Dictionary Folder**. A custom folder can contain `de.tsv` or `en.tsv` for synonyms and completion, or `de-en.tsv` and `en-de.tsv` for translations. The synonym format is one group of tab-separated synonyms per line. Translation rows use the source word followed by its translations. To supply spell-check dictionaries, use `de_DE.aff` and `de_DE.dic`, or `en_US.aff` and `en_US.dic` in UTF-8 or ISO-8859-1. Missing translation and spelling dictionaries use the bundled files. To return to the bundled dictionaries, select the dictionaries folder beside OniMD.

## Touch

Tap toolbar buttons, file rows or Live checkboxes to activate them. Swipe the editor, sidebar, Settings or the file picker to scroll. Drag the editor scrollbar or tap its track to jump. Double-tap a word or touch and hold it to open the selection menu for cutting, copying, pasting or selecting all. In the file picker, double-tap a file to open it. Under **Settings → Editor**, toggle **Editor scrollbar** or change **UI scale** between 100% and 125%. Switch starts at 125%, and desktop starts at 100%. Change the document text size independently with the toolbar buttons, Ctrl+Plus / Ctrl+Minus, or Ctrl+mouse wheel.

## Lists and tasks

Press Enter to continue bullet, numbered or task lists. A new task starts unchecked. Press Enter on an empty item to go up one level or leave the list. Use Tab and Shift+Tab on an item to change its nesting level. Live uses numbers at the first level, letters at the next and alternates at deeper levels. The list marker and indentation use the rendered layout while you write the item text. Moving the caret into the list prefix reveals its Markdown. Wrapped text aligns under the start of the item text. The saved source uses standard Markdown numbered markers at every level.

Click a task icon in Live to toggle it. A circle marks an open task, and a check-circle marks a completed task. Completed task text appears struck through until the task is unchecked. The change is stored as Markdown (`[ ]` or `[x]`) and can be undone.

## Obsidian syntax

Live supports `==highlights==`, `%%comments%%`, tasks and local note links such as `[[Project Plan|Plan]]`. Click or tap a rendered link to open the note. For relative note paths, OniMD looks next to the current file and then in its documents folder. A `#Heading` suffix jumps to a heading. Ctrl+left click opens HTTP and HTTPS links in the default browser in Edit and Live. When typing a line consisting only of hyphens, additional hyphens collapse to `---`. A leading space keeps the line literal. Typing `(`, `[`, `{`, `"`, `'` or a backtick also inserts its partner and leaves the cursor inside the pair. Typing the closing character again steps over the one already there, and Backspace removes both halves of a pair you have not filled in. Typing `**`, `==`, or `~~` also inserts a closing marker. Press Delete between the markers to remove the closing marker, or type over it to move past it. An apostrophe inside a word stays a single quote.

## Documents

By default the Files sidebar lists open documents. The current document has a stronger highlight. Closed files in the history have no colored background. Use New Document at the top to choose a save location first. The plus below the list creates an untitled draft in memory. Double-click, double-tap or touch and hold the document title in the top bar to rename it. In Files, double-tap or touch and hold a file row to rename it, including closed files in history. With a keyboard or mouse, use F2 or double-click the active row. Enter applies it and Esc cancels. An × closes an open document or removes a closed entry from the list. Ctrl+Tab switches between open documents. Use **Sidebar files** under **Settings → Files & recovery** to show file history.

The stack-minus button at the right of the file toolbar opens **Clear closed history**. Use **Include temporary drafts** to also clear recovery entries and schedule their deletion. The dialog keeps temporary drafts by default. A row’s × removes that entry from history or closes its open tab. Markdown names appear without their extension. Renaming a Markdown file keeps its extension on disk.

Use the Open button or Ctrl+O to choose a file or a folder in OniMD’s file browser. Click the address field or press Ctrl+L to enter a path. Press Enter or click the Return icon next to the address to go there. Ctrl+Z works in the address and filename fields. The editor and dialog fields group continuous typing and deletion into single undo steps. Selecting a folder adds its Markdown files, including those in subfolders, to file history. Use **Sidebar files** to see those entries. You can also drop files or folders onto the window. Ctrl+S saves, Ctrl+Shift+S opens Save As, Ctrl+F4 closes the active tab, and Ctrl+Shift+W closes all tabs. On macOS, Command+W also closes the active tab. OniMD’s file explorer is the default. On Windows, **Settings → Files & recovery → File dialog** can switch to the system dialogs. The browser has an address bar, folder navigation, an editable filename field, and a Markdown and text filter. Use the folder-plus button to create a folder while saving. The default documents folder is `Documents/OniMD`; set `ONIMD_DOCUMENTS` to choose another folder. OniMD continues to use existing TacoMD folders for documents, settings, file history, and recovery drafts. The previous `TACOMD_DOCUMENTS` variable still works when `ONIMD_DOCUMENTS` is unset.

OniMD writes a local recovery copy five minutes after the first unsaved edit and updates it at the configured autosave interval. Recovery copies are marked Temporary and live in OniMD’s private Temporary folder. On Windows this folder is under Local AppData. Save chooses a permanent location for a draft. Closing a tab, closing all tabs, or closing the window writes the latest unsaved text as a temporary draft without a confirmation dialog. To reopen a temporary draft, enable **Show file history** under **Settings → Files & recovery → Sidebar files** and select the draft in the Files sidebar. If a draft cannot be saved, OniMD keeps the document open and shows a status message. Saving over an existing document keeps its previous version in a session-specific `.bak` file. OniMD removes these backups on a clean exit when the save succeeded and the document still exists.

Removing a temporary draft from history hides it immediately and schedules deletion after the autosave interval plus ten seconds. Clear closed history lists the affected temporary drafts and their deletion status. With After typing selected, the delay is thirteen seconds. Ctrl+Z can restore an entry before the temporary copy expires. If OniMD is closed when the delay expires, it cleans up on the next launch. Clearing history leaves permanent files on disk.

## Find

Ctrl+F opens Find in the sidebar. Search ignores upper and lower case, including accented letters such as Ä and ä. Enter, Shift+Enter, F3 and Shift+F3 step through the results, and a row in the list jumps to that match. Click or tap in the Find field to place the caret at a letter, move it with Left, Right, Home and End, and type to change the query at that spot.

## Help

On the first launch with a new profile, OniMD opens **Welcome.md**. Reopen it with **Onigiri → Welcome** beside Settings. The same menu contains Focus mode, Fullscreen, Shortcuts, and Credits & license. The Credits & license document links to the GitHub repository. Editing a built-in document creates a temporary copy on the first change. Reopen the copy from the Files sidebar or use the Onigiri menu to open the original.

Open **Settings → Theme** for the theme preset, colors, and **Reset colors**. **Settings → Editor** contains the writing and interface controls. **Files & recovery** contains the file and recovery controls.

## Themes

The Theme dropdown offers Automatic, Light, Dark, Catppuccin Latte with pink, Solarized Light with green, Gacki, and Custom. Automatic follows the app appearance preference on Windows and macOS. On Linux it uses `GTK_THEME` when available.

Edit Background, Text or Highlight with a hex value or open the picker using the swatch. All builds use OniMD's color grid with touch, arrow keys and SDL controller directional buttons. Valid hex values preview live, and applying a change switches to Custom. The toolbar uses the selected background color. Live headings blend a little of the highlight color into the text color.

## Fonts

Choose **Settings → Editor → Editor font** to switch between Inter, Noto Sans, Roboto Mono, IBM Plex Sans, Roboto, Playwrite England Joined, ABeeZee, and Neuton. Inter is the default editor font. **Heading weight** switches Live headings between Regular and Bold at the same size. OniMD remembers your selection, and all eight fonts work offline. The app interface uses Noto Sans.

Click the folder icon beside **Editor font** and copy your `.ttf` or `.otf` files into the folder that opens. Open the font list again to select them. On a new Windows installation, the folder is `%APPDATA%\OniMD\fonts`.

Emoji and other symbols outside the editor font are drawn from a system symbol font, such as Segoe UI Emoji on Windows, Apple Color Emoji on macOS, or a Noto Emoji font on Linux. That font is opened the first time a document needs it, never at startup, so the editor stays light. Any system that has no symbol font left falls back to a small box with the code point, so a character is never an empty gap. To carry emoji on such a system, drop an `emoji.ttf` next to the fonts beside the executable and it is used first.

## Focus mode

Press F10 or choose **Enter focus mode** in the OniMD menu to hide the main toolbar and sidebar. On desktop, press F11 or use the fullscreen action in the same menu. On Switch, the menu shows F11 as unavailable. The Onigiri and Settings buttons remain in the upper-right corner. Choose Exit focus mode or press Esc to restore the previous layout.

## Build

### Nintendo Switch

The Switch build runs as Homebrew on the first-generation Switch. For direct Logitech K380 (Y-R0056) input it uses the KeyboardTaco HCI module and MissionControl 0.16.2 on the supported Horizon 21.1.0 / Atmosphère 1.12.2 emuMMC. Use the KeyboardTaco source version that supports refreshing the input address while the module is running.

Keyboard input from a Home Menu forwarder uses the KeyboardTaco HCI v8 module. Replace the NRO at the forwarder's configured path, install the embedded module from **Onigiri → Keyboard**, and restart into the selected emuMMC. The forwarder's service access list must allow `ktaco:in`.

Copy `OniMD.nro` into `/switch/OniMD/` and `KeyboardTacoClassic.nro` into `/switch/KeyboardTaco/` to see both branded entries in hbmenu. If you have the Switch ZIP, extract its `switch` folder to the SD card root. For quick access, highlight OniMD in hbmenu and press **X** to favorite it. You can also choose **Onigiri → Homebrew Menu favorites → Add favorite** inside OniMD. [Homebrew Menu favorite format](https://github.com/switchbrew/nx-hbmenu/blob/master/common/menu-entry.c)

If you need MissionControl, extract its official 0.16.2 archive into `/switch/KeyboardTaco/missioncontrol/`. Open **Onigiri → Keyboard** with touch, or press **+** and use the D-pad and **A**. If the HCI module is missing or needs an update, choose **Set up KeyboardTaco**, review the Hekate entry, then restart into that entry.

For a new K380, choose **Pair a keyboard**, hold a numbered button until it flashes, and select the keyboard. Follow the on-screen pairing prompt. The dialog closes when input is ready. OniMD remembers the address and tries to reconnect at startup and when it returns to the foreground. **Connect** in the dialog retries the saved connection. **Enter Bluetooth address** is available if discovery does not list the keyboard. Direct K380 input uses German QWERTZ.

To build the NRO, install devkitA64, libnx, Switch tools, `switch-sdl2` and `switch-sdl2_ttf` with their dependencies, plus CMake and Ninja. Build the module from the accompanying KeyboardTaco checkout, then pass the new KIP when building OniMD so the on-console setup can install it.

```powershell
.\build-switch.ps1 -KeyboardTacoSources ..\KeyboardTaco -KeyboardTacoKip ..\KeyboardTaco\build\release\payload\k380-hci.kip
```

The result is `build/switch/OniMD.nro`. Fonts, dictionaries, and the optional setup payload are bundled. OniMD stores its files in `/switch/OniMD/`. A build without an embedded KIP can use a module installed separately.

### Desktop

On Windows x64, run the `OniMD-…-windows-x64-setup.exe` release asset for a per-user installation with a Start menu entry and an uninstall option in Windows Settings. The Windows ZIP is also available for portable use.

Run `build.ps1` in PowerShell 7 (`pwsh`) on the target operating system. The default is Windows Debug, which opens OniMD after a successful build. Windows PowerShell 5.1 works as well. If that OniMD is still running, `build.ps1` stops with a short message instead of a linker error; pass `-CloseRunning` to close the instance first. A double-clicked run keeps its window open after an error until you press Enter.

| Target | Command | Output |
| --- | --- | --- |
| Windows x64 | `.\build.ps1` | `build/OniMD.exe` |
| Linux | `./build.ps1 -OS Linux` | `build/linux/OniMD` |
| macOS | `./build.ps1 -OS macOS` | `build/macos/OniMD` |

Add `-Configuration Release` for a release build. Windows uses the portable toolchain in `.tools` and places the SDL DLLs beside the executable. A system build needs a C++17 compiler, CMake 3.21 or newer, Ninja, SDL2 and SDL2_ttf development packages. Put CMake and Ninja on `PATH` and use `CMAKE_PREFIX_PATH` for dependencies installed in a custom location. You can pass a TTF or OTF path as a launch argument to override the editor font for that session.



### Local Windows installer

Run `.\tools\Build-LocalWindowsInstaller.ps1` in PowerShell 7.2 or newer to build a Windows installer from the current checkout. The script uses the version in `VERSION` and writes the installer to `build/release/v<version>/`. Pass `-OpenInstaller` to open the setup wizard after a successful build; the last wizard page then starts OniMD, and `-KeepOpen` keeps the window readable until you press Enter. Pass `-CloseRunning` to close a running OniMD before the wizard opens. The desktop shortcut **OniMD Installer bauen** runs the same flow through `.tools\Launch-LocalWindowsInstaller.ps1`, which finds PowerShell 7 automatically. NSIS 3 may be installed system-wide, placed in `.tools/nsis/`, or selected with `ONIMD_MAKENSIS`.

### Local release packages

From PowerShell 7.2 or newer on Windows, run:

```powershell
.\release.ps1 -Version v0.1.0
```

The script builds Windows x64, Linux x86_64 and Nintendo Switch in Release mode and saves the Windows installer and portable ZIP, Linux TAR.GZ, and Switch NRO under `build/release/v0.1.0/`. Use `-Platform Windows`, `-Platform Linux` or `-Platform Switch` to build an individual package. Linux and Switch also support running the script from Linux.

- **Windows** uses the existing `.tools` layout, `ONIMD_WINDOWS_TOOLS`, or the system build dependencies from the previous section. Install NSIS 3 or set `ONIMD_MAKENSIS` to the path to `makensis.exe`. [NSIS downloads](https://nsis.sourceforge.io/Download/)
- **Linux:** Use a native Linux x86_64 shell or a WSL x86_64 distribution. On Ubuntu install `g++ cmake ninja-build libsdl2-dev libsdl2-ttf-dev`. Use `-WslDistribution Ubuntu-24.04` to select a specific WSL distribution. At runtime the archive uses the system SDL2 and SDL2_ttf libraries. On Ubuntu these are provided by `libsdl2-2.0-0` and `libsdl2-ttf-2.0-0`.
- **Switch:** Install the devkitPro packages above and keep the compatible KeyboardTaco checkout beside OniMD, or pass `-KeyboardTacoSources`. If starting with an unmodified KeyboardTaco v0.4.2 checkout, apply `tools/keyboard-taco-v0.4.2-client.patch` to that checkout for the required client APIs. Use `-DevkitPro` or `-DevkitA64` for custom SDK paths. Pass `-KeyboardTacoKip` to embed a compatible setup payload. Pass `-KeyboardTacoNro` with a branded `KeyboardTacoClassic.nro` to also create the Switch ZIP containing both apps.

For a new GitHub release, push the source commit and its version tag, sign in with `gh auth login`, and run:

```powershell
.\release.ps1 -Version v0.1.0 -Publish
```

The command publishes the packages under the matching tag in `Kaio20/OniMD`. Use `-NotesFile` for custom release notes. The **Build release packages** workflow can also build Linux and Switch artifacts on demand.
