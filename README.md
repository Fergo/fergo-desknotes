# Fergo DeskNotes

Fergo DeskNotes is a portable sticky note for the Windows desktop. Run `bin\DeskNotes.exe` from a folder you can write to. To move the app, exit through the menu and move the entire `bin` folder.

![Fergo DeskNotes sticky note on Windows](docs/screenshot.png)

## Using the note

- Drag the top bar to move the note or drag an edge to resize it.
- Open the three-dot menu or right-click the system tray icon. Choose **Font...** to set the typeface and size, **Font Color...** for the text, or **Note Color...** for the background. These settings apply to the entire note.
- While editing, press **Ctrl + Plus** or **Ctrl + Minus** to change the size by one point (8–32 pt). The numeric keypad works too.
- The menu also lets you reset the note's position, enable startup with Windows, or exit.
- Left-click the tray icon to minimize windows and reveal the note.

Starting DeskNotes with Windows is optional. It uses the `DeskNotes` entry under `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`. Disable this option before moving the executable.

## Formatting as you type

| Style | Type | Keyboard shortcut |
| --- | --- | --- |
| Bold | `*bold*` | Ctrl+B |
| Italic | `_italic_` | Ctrl+I |
| Strikethrough | `~strikethrough~` | Ctrl+Shift+X |
| Bulleted list | A hyphen followed by a space at the start of a paragraph | Ctrl+Shift+L |

Keep both markers in the same paragraph. When you type the closing marker, DeskNotes removes the markers and applies the style. Press Ctrl+Z to undo the conversion.

In a list, press Enter to start the next item. Press Enter on an empty item to end the list.

The toolbar buttons apply formatting directly to selected text. Ctrl+V pastes plain text without triggering automatic formatting.

## Files and autosave

DeskNotes saves your note 500 ms after you stop typing, when the editor loses focus, and when you exit.

- `nota.txt` stores the text in UTF-8.
- `nota.rtf` preserves formatting, including bullets as paragraph formatting.
- `config.ini` stores the note's position, dimensions, font, font size, text color, and background color.

Close DeskNotes before editing `nota.txt` in another application. If the text in the two files differs, DeskNotes uses the plain text and discards the formatting.

## Building

Close the app and run the following command in PowerShell from the project folder.

```powershell
.\build.ps1
```

By default, the script uses the w64devkit installation from the `fergo-fast-gcode-viewer` project. Use the `-Toolkit` parameter to specify a different installation.

```powershell
.\build.ps1 -Toolkit 'C:\w64devkit'
```

The x64 executable uses Win32 and RichEdit. The note is a child window of `SHELLDLL_DefView` under `Progman` or `WorkerW`. This internal Explorer window hierarchy can vary across Windows versions. DeskNotes uses the system DPI for scaling and has been tested on Windows 10 build 19045.

## Debugging in VS Code

Open the project folder and select **DeskNotes (GDB)** in **Run and Debug**. To see how the note attaches to the desktop, press F9 on the first statement in `attach()` to set a breakpoint.

| Shortcut | Action |
| --- | --- |
| F5 | Build and start debugging |
| Ctrl+F5 | Run without debugging |
| Ctrl+Shift+B | Build the Debug version |
| F10 | Step over |
| F11 | Step into |
| Shift+F5 | Stop debugging |

The note labeled **Debug** uses `bin\Debug` and can run alongside the regular note. If the notes overlap, drag the **Debug** bar to separate them. After running with Ctrl+F5, exit the Debug instance through its menu before rebuilding.

To build `bin\DeskNotes.exe`, close the regular instance and run the **DeskNotes: Release** task.
