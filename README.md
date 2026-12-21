# Fergo DeskNotes

Fergo DeskNotes is a portable sticky note for the Windows desktop. Run `DeskNotes.exe` from a folder you can write to.

<p align="center">
  <img src="docs/screenshot.png" alt="Fergo DeskNotes sticky note on Windows">
</p>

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
| Strikethrough | `~strikethrough~` | Ctrl+S |
| Bulleted list | A hyphen followed by a space at the start of a paragraph | Ctrl+L |

Press **Ctrl+Enter** to mark the current line as complete or undo the mark. This toggles strikethrough on the entire line, including wrapped text, without inserting a line break.

Choose **Clear striked lines** from the menu to remove fully crossed-out lines and bullet items. Partially crossed-out lines stay in the note. Press **Ctrl+Z** to restore the entire batch.

Keep both markers in the same paragraph. When you type the closing marker, DeskNotes removes the markers and applies the style. Press Ctrl+Z to undo the conversion.

In a list, press Enter to start the next item. Press Enter on an empty item to end the list.

The toolbar buttons apply formatting directly to selected text. Ctrl+V pastes plain text without triggering automatic formatting.

## Files and autosave

DeskNotes saves your note 500 ms after you stop typing, when the editor loses focus, and when you exit. Press Ctrl+Shift+S to save immediately.

- `notes.txt` stores the text in UTF-8.
- `notes.rtf` preserves formatting, including bullets as paragraph formatting.
- `config.ini` stores the note's position, dimensions, font, font size, text color, and background color.

Close DeskNotes before editing `notes.txt` in another application. If the text in the two files differs, DeskNotes uses the plain text and discards the formatting.

## Building

Download [w64devkit for Windows x64](https://github.com/skeeto/w64devkit/releases/latest) and extract it into the project's `.tools` folder. The compiler should be at `.tools\w64devkit\bin\g++.exe`.

Close the app and run the following command in PowerShell from the project folder.

```powershell
.\build.ps1
```

If you already have w64devkit installed elsewhere, use `-Toolkit` to specify its location.

```powershell
.\build.ps1 -Toolkit 'C:\w64devkit'
```

The x64 executable uses Win32 and RichEdit. The note is a child window of `SHELLDLL_DefView` under `Progman` or `WorkerW`. This internal Explorer window hierarchy can vary across Windows versions. DeskNotes uses the system DPI for scaling and has been tested on Windows 10 build 19045.
