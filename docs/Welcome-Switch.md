# Welcome to OniMD on Nintendo Switch

OniMD is a free, open-source Markdown editor under the **AGPL-3.0**. Tap the Onigiri icon or press **+** and select **Welcome** to reopen this guide.

## Start OniMD from Sphaira

1. On your computer, copy `OniMD.nro` to `/switch/OniMD/OniMD.nro` on the microSD card. If you have the OniMD Switch ZIP, extract its `switch` folder into the root of the card.
2. Open **Sphaira → Homebrew**, select **OniMD**, and press **A**. If Sphaira was already running when you copied the file, restart Sphaira to refresh the list.
3. The Switch ZIP also includes `/switch/KeyboardTaco/KeyboardTacoClassic.nro`. Open **KeyboardTaco Classic** from the same Homebrew list when you want to test keyboard input on its own.

## Connect a Logitech K380 with KeyboardTaco

KeyboardTaco supports the Logitech K380 **Y-R0056** (Bluetooth Classic) on a first-generation Switch. The supported setup uses MissionControl 0.16.2 on Horizon 21.1.0 with Atmosphère 1.12.2 in emuMMC. [KeyboardTaco setup guide](https://github.com/Kaio20/KeyboardTaco#set-up-from-the-switch)

1. In OniMD, tap the Onigiri icon and choose **Keyboard**. With a controller, press **+**, then use the D-pad and **A**.
2. Select **Set up KeyboardTaco** or **Update KeyboardTaco** when offered, review the selected emuMMC profile, and restart into that profile when prompted. If you still need MissionControl, put the extracted `atmosphere/` and `config/` folders from the official 0.16.2 archive in `/switch/KeyboardTaco/missioncontrol/`. [MissionControl 0.16.2](https://github.com/ndeadly/MissionControl/releases/tag/v0.16.2)
3. Reopen **Onigiri → Keyboard** and choose **Pair a keyboard**. Hold an unused numbered button on the K380 until it flashes, then select the keyboard in OniMD. If a number appears, type it on the K380 and press **Enter**.
4. Type a few words in a draft to check the connection. For later sessions, wake the K380 on the same numbered slot. If it stays disconnected, choose **Connect**. If pairing discovery misses the K380, use **Enter Bluetooth address**. Direct K380 input uses German QWERTZ.

For an existing Home Menu forwarder, replace the NRO at its configured path and install the KeyboardTaco module through the steps above. Forwarder launch uses the `ktaco:in` service, which the forwarder's service access list must allow.

## Your first Markdown note

1. With the keyboard connected, press **Ctrl+N** for a draft. Type `# Shopping list` as the first line and `- [ ] Buy rice` as the next.
2. In **Live**, tap the circle to check off the task. Move the caret into the heading or task marker to see and edit its Markdown. Use the Edit/Live button to switch to **Edit**, where all Markdown markers stay visible alongside the formatting.
3. Press **Ctrl+S** and pick a name and location. To reopen a note, press **Ctrl+O** or choose it from **Files**.

Swipe to scroll the editor or file picker. You can also drag the editor scrollbar. Double-tap a word or touch and hold it to select it and show the edit menu. To rename a document, double-tap its title or its row in **Files**, including files in history. Hold **↑** or **↓** to move quickly through the text. **Settings → Editor** contains **UI scale** and **Editor scrollbar**. Open **Onigiri → Shortcuts** for the rest of the keyboard shortcuts.
