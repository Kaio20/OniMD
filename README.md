# OniMD

<img src="assets/onimd-filled-background.png" alt="OniMD logo" width="96">

OniMD starts in Live by default and restores the last editor mode, zoom, and sidebar layout on restart. The active line in Live shows Markdown markers alongside styled text. Other lines render the formatting and hide the markers. Edit shows the Markdown source throughout the document. The toolbar uses [Phosphor Regular icons](https://phosphoricons.com/).

The Outline footer shows words first and characters second. Character totals include spaces and line breaks. Hide the footer in Settings.

Find sits with the sidebar tools on the left. The right side has the Edit/Live toggle, zoom, Undo, Redo and Settings. Press Ctrl+F or click Find. The sidebar lists matches in the current document with line numbers and a short excerpt. Click a result to select it in the editor. Enter and Shift+Enter move between results while the search field has focus. F3 and Shift+F3 also work from the editor.

Click a formatting item at the end of a line to apply it to the text already there. Headings, lists, tasks and quotes put their markers at the beginning of the line. Inline formatting wraps the existing text or the selected text.

Open Writing suggestions with the Translate icon. Below the completion, switch between Synonyms and Translation for the selected word or the word at the caret. Click a suggestion to insert it, press Tab to complete a word, or use Shift+Tab to highlight an alternative and release Shift to apply it. The English and German dictionaries work offline and ship in the dictionaries folder beside the executable.

At the bottom, choose Deutsch for German synonyms and German-to-English translation, English for English synonyms and English-to-German translation, or All to look up both languages. Translations are labeled with their target language. Dictionary folder lets you select a folder containing `de.tsv`, `en.tsv`, or both. Each UTF-8 TSV line contains a group of tab-separated synonyms. To customize translation entries, add `de-en.tsv` or `en-de.tsv` with the source word in the first column and translations in the following columns. OniMD uses the bundled translation file for any direction without a custom file. To return to the bundled dictionaries, select the dictionaries folder beside OniMD. The language, folder, and selected tab are saved between sessions.

## Touch

Tap toolbar buttons, file rows or Live checkboxes to activate them. Swipe the editor, sidebar or Settings to scroll. Touch and hold a word to select it, then use the touch menu to cut, copy, paste or select all.

## Lists and tasks

Press Enter to continue bullet, numbered or task lists. A new task starts unchecked. Press Enter on an empty item to go up one level or leave the list. Use Tab and Shift+Tab on an item to change its nesting level. Live uses numbers at the first level, letters at the next and alternates at deeper levels. The saved source uses standard Markdown numbered markers at every level.

Click a task checkbox in Live to toggle it. Completed task text appears struck through until the task is unchecked. The change is stored as Markdown (`[ ]` or `[x]`) and can be undone.

## Obsidian syntax

Live supports `==highlights==`, `%%comments%%`, tasks and local note links such as `[[Project Plan|Plan]]`. Click or tap a rendered link to open the note. For relative note paths, OniMD looks next to the current file and then in its documents folder. A `#Heading` suffix jumps to a heading. When typing a line consisting only of hyphens, additional hyphens collapse to `---`. A leading space keeps the line literal. Typing `(`, `[`, `{`, `"`, `'` or a backtick also inserts its partner and leaves the cursor inside the pair. Typing the closing character again steps over the one already there, and Backspace removes both halves of a pair you have not filled in. An apostrophe inside a word stays a single quote.

## Documents

The Files sidebar shows open documents in a shade of the highlight color, with a stronger highlight for the current document. Closed files in the history have no colored background. Use New Document at the top to choose a save location first. The plus below the list creates an untitled draft in memory. Press F2, double-click the active name, or touch and hold a file row to edit its name directly in the sidebar. Enter applies it and Esc cancels. An × closes an open document or removes a closed entry from the list. Ctrl+Tab switches between open documents. Turn off File history in Settings to show only open documents.

The stack-minus button at the right of the file toolbar clears closed entries from history. A row’s × removes that entry from history or closes its open tab. Markdown names appear without their extension. Renaming a Markdown file keeps its extension on disk.

Use the Open button or Ctrl+O to choose a file or a folder in OniMD’s file browser. Click the address field or press Ctrl+L to enter a path. Press Enter or click the Return icon next to the address to go there. Ctrl+Z works in the address and filename fields. The editor and dialog fields group continuous typing and deletion into single undo steps. A folder adds its Markdown files, including those in subfolders, to history. You can also drop files or folders onto the window. Ctrl+S saves, Ctrl+Shift+S opens Save As, Ctrl+W closes the active tab, and Ctrl+Shift+W closes all tabs. On Windows, Settings → File dialogs switches between the native system dialogs and OniMD’s browser. Other platforms use OniMD’s browser. The browser has an address bar, folder navigation, an editable filename field, and a Markdown and text filter. Use the folder-plus button to create a folder while saving. The default documents folder is `Documents/OniMD`; set `ONIMD_DOCUMENTS` to choose another folder. OniMD continues to use existing TacoMD folders for documents, settings, file history, and recovery drafts. The previous `TACOMD_DOCUMENTS` variable still works when `ONIMD_DOCUMENTS` is unset.

OniMD writes a local recovery copy five minutes after the first unsaved edit and updates it at the configured autosave interval. Recovery copies are marked Temporary and live in OniMD’s private Temporary folder. On Windows this folder is under Local AppData. Save chooses a permanent location for a draft. Closing an unsaved tab keeps a temporary draft immediately, even before five minutes have passed. Close All offers Save and Discard for unsaved changes. Once a document has been explicitly saved in the current session, autosave writes to that file and keeps its previous version as a `.bak` file.

Removing a temporary draft from history hides it immediately and schedules deletion after the autosave interval plus ten seconds. Clear closed history lists the affected temporary drafts and their deletion status. With After typing selected, the delay is thirteen seconds. Ctrl+Z can restore an entry before the temporary copy expires. If OniMD is closed when the delay expires, it cleans up on the next launch. Clearing history leaves permanent files on disk.

## Help

Open Shortcuts or Credits in Settings to read the bundled Markdown files. Close their tabs to hide them.

## Themes

The Theme dropdown offers Automatic, Light, Dark, Catppuccin Latte with pink, Solarized Light with green, Gacki, and Custom. Automatic follows the app appearance preference on Windows and macOS. On Linux it uses `GTK_THEME` when available.

Edit Background, Text or Highlight with a hex value or open the picker using the swatch. All builds use OniMD's color grid with touch, arrow keys and SDL controller directional buttons. Valid hex values preview live, and applying a change switches to Custom. The editor uses the selected text color directly, and the toolbar uses the selected background color.

## Fonts

Choose **Editor font** in Settings to switch between Noto Sans, Roboto Mono, IBM Plex Sans, Roboto, Playwrite England Joined, ABeeZee, and Neuton. The choice is saved between sessions. Noto Sans is the default editor font and the font used for the app interface. All seven fonts work offline.

Emoji and other symbols outside the editor font are drawn from a system symbol font, such as Segoe UI Emoji on Windows, Apple Color Emoji on macOS, or a Noto Emoji font on Linux. That font is opened the first time a document needs it, never at startup, so the editor stays light. Any system that has no symbol font left falls back to a small box with the code point, so a character is never an empty gap. To carry emoji on such a system, drop an `emoji.ttf` next to the fonts beside the executable and it is used first.

## Focus mode

Press F10 or choose Enter focus mode in Settings to hide the toolbar and sidebar. Press F11 or use the fullscreen button in Settings to toggle fullscreen. The settings gear stays in the upper-right corner. Choose Exit focus mode or press Esc to restore the previous layout.

## Build

Run `build.ps1` in PowerShell 7 (`pwsh`) on the target operating system. The default is Windows Debug, which opens OniMD after a successful build.

| Target | Command | Output |
| --- | --- | --- |
| Windows x64 | `.\build.ps1` | `build/OniMD.exe` |
| Linux | `./build.ps1 -OS Linux` | `build/linux/OniMD` |
| macOS | `./build.ps1 -OS macOS` | `build/macos/OniMD` |

Add `-Configuration Release` for a release build. Windows uses the portable toolchain in `.tools` and places the SDL DLLs beside the executable. A system build needs a C++17 compiler, CMake 3.21 or newer, Ninja, SDL2 and SDL2_ttf development packages. Put CMake and Ninja on `PATH` and use `CMAKE_PREFIX_PATH` for dependencies installed in a custom location. You can pass a TTF or OTF path as a launch argument to override the editor font for that session.
