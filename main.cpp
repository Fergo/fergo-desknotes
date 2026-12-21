#define NOMINMAX
#include <windows.h>
#include <dlgs.h>
#include <richedit.h>
#include <tom.h>
#include <cwctype>
#include <shellapi.h>
#include <shldisp.h>
#include <algorithm>
#include <string>
#include <vector>
#include <cstdio>
#include <cerrno>
using namespace std;
// Separate mutex names let Debug and Release run in the same session.
#ifdef DESKNOTES_DEBUG
constexpr auto instanceName = L"Local\\DeskNotes.Debug";
constexpr auto trayName = L"DeskNotes (Debug)";
constexpr auto grip = L"Debug";
#else
constexpr auto instanceName = L"Local\\DeskNotes.Single";
constexpr auto trayName = L"DeskNotes";
constexpr auto grip = L"\u283f";
#endif
// The hidden host owns the tray icon and timers. Explorer hosts the note and its RichEdit child.
HWND host, note, edit;
HINSTANCE app;
HFONT fontUI;
wstring dir, ini, txt, rtf;
NOTIFYICONDATAW tray{};
UINT restartMsg;
COLORREF paper = RGB(255, 242, 169);
COLORREF ink = RGB(52, 45, 28);
wchar_t face[LF_FACESIZE] = L"Segoe UI";
constexpr int minPt = 8, maxPt = 32;
int dpi = 96, pt = 12;
bool dirty = false, loading = false, failed = false, closing = false;
constexpr UINT iconMsg = WM_APP + 1;

enum {
    Bold = 1,
    Italic,
    Strike,
    Bullet,
    Show,
    OpenFolder,
    ClearStriked,
    Color,
    Font,
    FontColor,
    Smaller,
    Larger,
    Reset,
    Startup,
    About,
    Quit
};

// Layout constants use 96 DPI. Saved window coordinates are already scaled.
int px(int n) {
    return MulDiv(n, dpi, 96);
}

int setting(const wchar_t *key, int def) {
    return GetPrivateProfileIntW(L"Note", key, def, ini.c_str());
}

void put(const wchar_t *key, int value) {
    WritePrivateProfileStringW(L"Note", key, to_wstring(value).c_str(), ini.c_str());
}

void geometry() {
    RECT r;
    if (!GetWindowRect(note, &r))
        return;
    put(L"X", r.left);
    put(L"Y", r.top);
    put(L"W", r.right - r.left);
    put(L"H", r.bottom - r.top);
}

// Use CRLF for both the buffer length and the exported text so multiline notes round-trip correctly.
string utf8() {
    GETTEXTLENGTHEX len{GTL_NUMCHARS | GTL_USECRLF | GTL_PRECISE, 1200};
    int n = SendMessage(edit, EM_GETTEXTLENGTHEX, (WPARAM)&len, 0);
    vector<wchar_t> w(max(n, 0) + 2);
    GETTEXTEX get{DWORD(w.size() * 2), GT_USECRLF, 1200, nullptr, nullptr};
    int count = SendMessage(edit, EM_GETTEXTEX, (WPARAM)&get, (LPARAM)w.data());
    string out(count * 4, 0);
    out.resize(WideCharToMultiByte(CP_UTF8, 0, w.data(), count, out.data(), out.size(), nullptr, nullptr));
    return out;
}

// RichEdit streams RTF in chunks. The cookie points to the string owned by save().
DWORD CALLBACK collect(DWORD_PTR p, LPBYTE b, LONG n, LONG *done) {
    ((string *)p)->append((char *)b, n);
    *done = n;
    return 0;
}

// Close the temporary file before replacing the saved copy so a failed write leaves the original intact.
bool replaceFile(const wstring &path, const string &data) {
    auto tmp = path;
    tmp += L".tmp";
    FILE *f = _wfopen(tmp.c_str(), L"wb");
    if (!f)
        return false;
    bool written = fwrite(data.data(), 1, data.size(), f) == data.size();
    return fclose(f) == 0 && written &&
           MoveFileEx(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

bool save() {
    KillTimer(host, 1);
    if (!dirty || !IsWindow(edit))
        return true;
    string rich;
    EDITSTREAM stream{(DWORD_PTR)&rich, 0, collect};
    SendMessage(edit, EM_STREAMOUT, SF_RTF, (LPARAM)&stream);
    // Save plain text even if RichEdit could not export the formatting.
    bool ok = replaceFile(txt, utf8()) && !stream.dwError && replaceFile(rtf, rich);
    dirty = !ok;
    // Show one warning until a successful save clears the error.
    if (!ok && !failed) {
        tray.uFlags = NIF_INFO;
        lstrcpy(tray.szInfoTitle, L"DeskNotes");
        lstrcpy(tray.szInfo, L"Could not save the note. Check the folder permissions.");
        Shell_NotifyIcon(NIM_MODIFY, &tray);
    }
    failed = !ok;
    InvalidateRect(note, nullptr, FALSE);
    return ok;
}

void changed() {
    if (!loading) {
        dirty = true;
        // Reusing the timer ID restarts the delay after each edit.
        SetTimer(host, 1, 500, nullptr);
    }
}

// Missing files are expected on first launch. Other read errors must reach the caller.
bool readFile(const wstring &file, string &data) {
    FILE *f = _wfopen(file.c_str(), L"rb");
    if (!f)
        return errno == ENOENT;
    char buffer[8192];
    while (size_t count = fread(buffer, 1, sizeof(buffer), f))
        data.append(buffer, count);
    bool ok = !ferror(f);
    fclose(f);
    return ok;
}

void style(int size) {
    CHARFORMAT2W c{};
    c.cbSize = sizeof(c);
    // Leave inline styles out of the mask to preserve bold, italic and strikethrough.
    c.dwMask = CFM_FACE | CFM_SIZE | CFM_COLOR;
    // RichEdit measures font height in twips (20 per point).
    c.yHeight = size * 20;
    c.crTextColor = ink;
    lstrcpy(c.szFaceName, face);
    SendMessage(edit, EM_SETCHARFORMAT, SCF_ALL, (LPARAM)&c);
}

void setFontSize(int size) {
    pt = clamp(size, minPt, maxPt);
    style(pt);
    put(L"FontSize", pt);
    changed();
}

UINT_PTR CALLBACK fontDialog(HWND dialog, UINT message, WPARAM, LPARAM) {
    // Keep bold and italic local to formatted passages.
    if (message == WM_INITDIALOG)
        EnableWindow(GetDlgItem(dialog, cmb2), FALSE);
    return 0;
}

void pickFont() {
    LOGFONTW font{};
    font.lfHeight = -MulDiv(pt, dpi, 72);
    font.lfWeight = FW_NORMAL;
    font.lfCharSet = DEFAULT_CHARSET;
    lstrcpy(font.lfFaceName, face);
    CHOOSEFONTW picker{};
    picker.lStructSize = sizeof(picker);
    picker.hwndOwner = host;
    picker.lpLogFont = &font;
    picker.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT | CF_LIMITSIZE | CF_FORCEFONTEXIST |
                   CF_NOVERTFONTS | CF_ENABLEHOOK;
    picker.lpfnHook = fontDialog;
    picker.nSizeMin = minPt;
    picker.nSizeMax = maxPt;
    if (ChooseFontW(&picker)) {
        lstrcpy(face, font.lfFaceName);
        WritePrivateProfileStringW(L"Note", L"FontName", face, ini.c_str());
        setFontSize((picker.iPointSize + 5) / 10);
    }
}

void restore() {
    // Ignore change notifications during the initial import and font setup.
    loading = true;
    string plain, rich;
    if (!readFile(rtf, rich))
        rich.clear();
    if (!readFile(txt, plain)) {
        MessageBox(nullptr, L"Could not read notes.txt. Check the file permissions.", L"DeskNotes",
                   MB_ICONERROR);
        PostMessage(host, WM_CLOSE, 0, 0);
        return;
    }
    // Strip the optional UTF-8 BOM before comparing the TXT and RTF content.
    if (plain.compare(0, 3, "\xef\xbb\xbf") == 0)
        plain.erase(0, 3);
    if (!rich.empty()) {
        SETTEXTEX s{ST_DEFAULT, CP_ACP};
        SendMessage(edit, EM_SETTEXTEX, (WPARAM)&s, (LPARAM)rich.c_str());
    }
    // An external edit to the TXT takes precedence over stale formatting in the RTF.
    if (rich.empty() || utf8() != plain) {
        int n = MultiByteToWideChar(CP_UTF8, 0, plain.data(), plain.size(), nullptr, 0);
        wstring w(n, 0);
        MultiByteToWideChar(CP_UTF8, 0, plain.data(), plain.size(), w.data(), n);
        SetWindowText(edit, w.c_str());
    }
    style(pt);
    // Keep the initial import out of the user's undo history.
    SendMessage(edit, EM_EMPTYUNDOBUFFER, 0, 0);
    SendMessage(edit, EM_SETSEL, 0, 0);
    loading = false;
}

void format(int id) {
    SetFocus(edit);
    // Bullets are paragraph formatting, so they add no characters to the plain text.
    if (id == Bullet) {
        PARAFORMAT2 p{};
        p.cbSize = sizeof(p);
        SendMessage(edit, EM_GETPARAFORMAT, 0, (LPARAM)&p);
        p.dwMask = PFM_NUMBERING | PFM_OFFSET | PFM_STARTINDENT;
        p.wNumbering = p.wNumbering ? 0 : PFN_BULLET;
        p.dxOffset = p.wNumbering ? 300 : 0;
        p.dxStartIndent = 0;
        SendMessage(edit, EM_SETPARAFORMAT, 0, (LPARAM)&p);
    } else {
        CHARFORMAT2W c{};
        c.cbSize = sizeof(c);
        SendMessage(edit, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&c);
        c.dwMask = id == Bold ? CFM_BOLD : id == Italic ? CFM_ITALIC : CFM_STRIKEOUT;
        c.dwEffects ^= c.dwMask;
        SendMessage(edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&c);
    }
    changed();
}

// Use native RichEdit offsets. Expanding line breaks to CRLF would shift later positions.
wstring textRange(LONG start, LONG end) {
    if (end <= start)
        return {};
    wstring text(end - start + 1, 0);
    TEXTRANGEW range{{start, end}, text.data()};
    text.resize(SendMessage(edit, EM_GETTEXTRANGE, 0, (LPARAM)&range));
    return text;
}

bool inList() {
    PARAFORMAT2 p{};
    p.cbSize = sizeof(p);
    SendMessage(edit, EM_GETPARAFORMAT, 0, (LPARAM)&p);
    return p.wNumbering == PFN_BULLET;
}

ITextDocument *editorDocument() {
    IUnknown *ole = nullptr;
    ITextDocument *doc = nullptr;
    if (!SendMessage(edit, EM_GETOLEINTERFACE, 0, (LPARAM)&ole))
        return nullptr;
    // w64devkit does not export IID_ITextDocument in libuuid.
    constexpr IID documentId{0x8cc497c0, 0xa1df, 0x11ce, {0x80, 0x98, 0x00, 0xaa, 0x00, 0x47, 0xbe, 0x5d}};
    ole->QueryInterface(documentId, (void **)&doc);
    ole->Release();
    return doc;
}

// Convert typed markers after RichEdit inserts them so Undo restores the literal text.
void convertShortcut(wchar_t marker) {
    CHARRANGE caret{};
    SendMessage(edit, EM_EXGETSEL, 0, (LPARAM)&caret);
    LONG end = caret.cpMin;
    if (end < 2 || end != caret.cpMax)
        return;
    bool list = marker == L' ';
    // List detection needs only the paragraph boundary and two typed characters.
    LONG start = max(0L, end - (list ? 3L : 4096L));
    auto text = textRange(start, end);
    if (text.empty() || text.back() != marker)
        return;
    if (list) {
        if ((text != L"- " && text != L"\r- ") || inList())
            return;
        start = end - 2;
    } else {
        // Skip the closing marker when searching backward for its opening pair.
        auto open = text.rfind(marker, text.size() - 2);
        // Reject empty spans, padded text, matches across paragraphs and markers inside words.
        if (open == wstring::npos || open + 2 >= text.size() ||
            (open && (iswalnum(text[open - 1]) || text[open - 1] == marker)) || iswspace(text[open + 1]) ||
            iswspace(text[text.size() - 2]) || text.find_first_of(L"\r\n", open) != wstring::npos)
            return;
        start += LONG(open);
    }

    ITextDocument *doc = editorDocument();
    if (!doc)
        return;
    SendMessage(edit, EM_STOPGROUPTYPING, 0, 0);
    // Group delimiter removal and formatting into one undo step.
    doc->BeginEditCollection();
    auto removeRange = [](LONG from, LONG to) {
        SendMessage(edit, EM_SETSEL, from, to);
        SendMessage(edit, EM_REPLACESEL, TRUE, (LPARAM)L"");
    };
    if (list) {
        // Apply the bullet first so Undo restores the prefix without leaving the bullet active.
        format(Bullet);
        removeRange(start, end);
    } else {
        // Remove the right marker first to preserve the left marker's offset.
        removeRange(end - 1, end);
        removeRange(start, start + 1);
        SendMessage(edit, EM_SETSEL, start, end - 2);
        CHARFORMAT2W c{};
        c.cbSize = sizeof(c);
        c.dwMask = marker == L'*' ? CFM_BOLD : marker == L'_' ? CFM_ITALIC : CFM_STRIKEOUT;
        c.dwEffects = c.dwMask;
        SendMessage(edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&c);
        // Collapse the selection so clearing the effect only affects subsequent typing.
        SendMessage(edit, EM_SETSEL, end - 2, end - 2);
        c.dwEffects = 0;
        SendMessage(edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&c);
        changed();
    }
    doc->EndEditCollection();
    doc->Release();
    SendMessage(edit, EM_STOPGROUPTYPING, 0, 0);
}

// Search for paragraph breaks rather than screen lines so wrapped tasks stay together.
void toggleCompletedLine() {
    CHARRANGE saved{};
    SendMessage(edit, EM_EXGETSEL, 0, (LPARAM)&saved);
    FINDTEXTEXW boundary{{saved.cpMin, 0}, L"\r", {}};
    LONG start = SendMessage(edit, EM_FINDTEXTEXW, 0, (LPARAM)&boundary) + 1;
    boundary.chrg = {saved.cpMin, -1};
    LONG end = SendMessage(edit, EM_FINDTEXTEXW, FR_DOWN, (LPARAM)&boundary);
    if (end < 0) {
        GETTEXTLENGTHEX length{GTL_NUMCHARS | GTL_PRECISE, 1200};
        end = SendMessage(edit, EM_GETTEXTLENGTHEX, (WPARAM)&length, 0);
    }
    if (start >= end)
        return;

    SendMessage(edit, EM_SETSEL, start, end);
    CHARFORMAT2W c{};
    c.cbSize = sizeof(c);
    SendMessage(edit, EM_GETCHARFORMAT, SCF_SELECTION, (LPARAM)&c);
    // A partially struck task should become fully complete on the first press.
    bool complete = (c.dwMask & CFM_STRIKEOUT) && (c.dwEffects & CFE_STRIKEOUT);
    c.dwMask = CFM_STRIKEOUT;
    c.dwEffects = complete ? 0 : CFE_STRIKEOUT;
    SendMessage(edit, EM_SETCHARFORMAT, SCF_SELECTION, (LPARAM)&c);
    SendMessage(edit, EM_EXSETSEL, 0, (LPARAM)&saved);
    changed();
}

void clearStrikedLines() {
    GETTEXTLENGTHEX length{GTL_NUMCHARS | GTL_PRECISE, 1200};
    LONG end = SendMessage(edit, EM_GETTEXTLENGTHEX, (WPARAM)&length, 0);
    if (end <= 0)
        return;

    ITextDocument *doc = editorDocument();
    if (!doc)
        return;

    // Inspect whole paragraphs without moving the user's selection. Mixed formatting
    // returns tomUndefined, so a single struck word never removes a longer task.
    wstring text = textRange(0, end);
    vector<CHARRANGE> removals;
    for (LONG start = 0; start < end;) {
        auto separator = text.find(L'\r', start);
        LONG stop = separator == wstring::npos ? end : LONG(separator);
        ITextRange *line = nullptr;
        if (stop > start && SUCCEEDED(doc->Range(start, stop, &line))) {
            ITextFont *font = nullptr;
            LONG strike = tomUndefined;
            if (SUCCEEDED(line->GetFont(&font))) {
                font->GetStrikeThrough(&strike);
                font->Release();
            }
            line->Release();
            if (strike == tomTrue) {
                if (!removals.empty() && removals.back().cpMax == start)
                    removals.back().cpMax = stop;
                else
                    removals.push_back({start, stop});
                auto &block = removals.back();
                if (stop < end)
                    ++block.cpMax;
                else if (block.cpMin > 0)
                    --block.cpMin; // The last paragraph has no trailing separator.
            }
        }
        start = stop + 1;
    }

    // Delete backwards to keep offsets valid and make Ctrl+Z restore the whole batch.
    if (!removals.empty()) {
        SendMessage(edit, EM_STOPGROUPTYPING, 0, 0);
        doc->BeginEditCollection();
        for (auto it = removals.rbegin(); it != removals.rend(); ++it) {
            // A final Enter can leave an empty numbered paragraph after the completed items.
            bool mergeLast = it->cpMax == end && text.back() != L'\r';
            if (it->cpMax == end && !mergeLast) {
                SendMessage(edit, EM_SETSEL, end, end);
                if (inList()) {
                    mergeLast = true;
                    if (it->cpMin > 0)
                        --it->cpMin;
                }
            }
            // RichEdit can transfer the last paragraph's bullet to the preceding heading.
            // Match the surviving paragraph before deleting the separator.
            if (mergeLast) {
                bool keepBullet = false;
                if (it->cpMin > 0) {
                    SendMessage(edit, EM_SETSEL, it->cpMin, it->cpMin);
                    keepBullet = inList();
                }
                SendMessage(edit, EM_SETSEL, end, end);
                if (inList() != keepBullet)
                    format(Bullet);
            }
            SendMessage(edit, EM_EXSETSEL, 0, (LPARAM)&*it);
            SendMessage(edit, EM_REPLACESEL, TRUE, (LPARAM)L"");
        }
        doc->EndEditCollection();
        SendMessage(edit, EM_STOPGROUPTYPING, 0, 0);
        changed();
    }
    doc->Release();
}

// Wrapped lines share a paragraph. Check for actual paragraph breaks or document boundaries.
bool emptyListItem() {
    if (!inList())
        return false;
    CHARRANGE caret{};
    SendMessage(edit, EM_EXGETSEL, 0, (LPARAM)&caret);
    LONG pos = caret.cpMin;
    if (pos != caret.cpMax || (pos && textRange(pos - 1, pos) != L"\r"))
        return false;
    auto next = textRange(pos, pos + 1);
    return next.empty() || next == L"\r";
}

// Explorer can host the desktop view under either Progman or WorkerW.
HWND desktop() {
    HWND view = nullptr;
    EnumWindows(
        [](HWND h, LPARAM p) -> BOOL {
            auto v = FindWindowEx(h, nullptr, L"SHELLDLL_DefView", nullptr);
            if (v) {
                wchar_t name[64];
                GetClassName(h, name, 64);
                if (!lstrcmp(name, L"WorkerW") || !lstrcmp(name, L"Progman")) {
                    *(HWND *)p = v;
                    return FALSE;
                }
            }
            return TRUE;
        },
        (LPARAM)&view);
    return view;
}

RECT position(bool reset) {
    RECT a;
    SystemParametersInfo(SPI_GETWORKAREA, 0, &a, 0);
    int w = reset ? px(340) : max(px(210), setting(L"W", px(340)));
    int h = reset ? px(360) : max(px(130), setting(L"H", px(360)));
    int x = reset ? a.right - w - px(32) : setting(L"X", a.right - w - px(32));
    int y = reset ? a.top + px(48) : setting(L"Y", a.top + px(48));
    RECT r{x, y, x + w, y + h};
    // Keep the note reachable if its previous monitor was disconnected.
    HMONITOR mon = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfo(mon, &mi);
    a = mi.rcWork;
    w = min(w, int(a.right - a.left));
    h = min(h, int(a.bottom - a.top));
    x = clamp(x, int(a.left), int(a.right) - w);
    y = clamp(y, int(a.top), int(a.bottom) - h);
    return {x, y, x + w, y + h};
}

void place(bool reset) {
    RECT r = position(reset);
    // Saved positions use screen coordinates. Child windows use their parent's client coordinates.
    MapWindowPoints(nullptr, GetParent(note), (POINT *)&r, 2);
    // HWND_TOP orders the note among desktop children, below ordinary application windows.
    SetWindowPos(note, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

LRESULT CALLBACK editorProc(HWND, UINT, WPARAM, LPARAM);
WNDPROC original;

void attach() {
    HWND parent = desktop();
    if (!parent) {
        // Explorer may still be rebuilding the desktop after a restart.
        SetTimer(host, 2, 1500, nullptr);
        return;
    }
    KillTimer(host, 2);
    // Reuse the editor when Explorer changes parents so unsaved edits survive.
    if (IsWindow(note)) {
        if (GetParent(note) != parent)
            SetParent(note, parent);
    } else {
        note = CreateWindowEx(WS_EX_TOOLWINDOW, L"DeskNote", L"DeskNotes", WS_CHILD | WS_CLIPCHILDREN, 0, 0,
                              10, 10, parent, nullptr, app, nullptr);
        edit = CreateWindowEx(0, MSFTEDIT_CLASS, L"",
                              WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN |
                                  ES_NOHIDESEL,
                              0, 0, 1, 1, note, nullptr, app, nullptr);
        if (!edit) {
            MessageBox(nullptr, L"Could not create the note.", L"DeskNotes", MB_ICONERROR);
            PostQuitMessage(1);
            return;
        }
        // Keep the native RichEdit procedure for messages the subclass does not handle.
        original = (WNDPROC)SetWindowLongPtr(edit, GWLP_WNDPROC, (LONG_PTR)editorProc);
        SendMessage(edit, EM_EXLIMITTEXT, 0, 16000000);
        SendMessage(edit, EM_SETBKGNDCOLOR, 0, paper);
        SendMessage(edit, EM_SETEVENTMASK, 0, ENM_CHANGE);
        restore();
    }
    place(false);
}

LRESULT CALLBACK editorProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN && w == VK_RETURN && (GetKeyState(VK_CONTROL) & 0x8000)) {
        if (!(l & (1L << 30))) // Ignore key repeats while Enter is held down.
            toggleCompletedLine();
        return 0;
    }
    // Handle Enter before RichEdit inserts another paragraph on keydown.
    if (m == WM_KEYDOWN && w == VK_RETURN && emptyListItem()) {
        format(Bullet);
        return 0;
    }
    if (m == WM_CHAR) {
        if (w == L'*' || w == L'_' || w == L'~' || w == L' ') {
            LRESULT result = CallWindowProc(original, h, m, w, l);
            convertShortcut(wchar_t(w));
            return result;
        }
    }
    if (m == WM_KILLFOCUS)
        save();
    if (m == WM_MOUSEWHEEL && !(GET_KEYSTATE_WPARAM(w) & MK_CONTROL)) {
        SendMessage(h, EM_LINESCROLL, 0, -3 * GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA);
        return 0;
    }
    if (m == WM_PASTE) {
        // Paste Unicode text so it inherits the note's formatting.
        SendMessage(h, EM_PASTESPECIAL, CF_UNICODETEXT, 0);
        return 0;
    }
    if (m == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000)) {
        bool shift = GetKeyState(VK_SHIFT) & 0x8000;
        if (shift && w == 'S') {
            save();
            return 0;
        }
        int id = w == 'B' ? Bold : w == 'I' ? Italic : w == 'S' ? Strike : w == 'L' ? Bullet : 0;
        if (id) {
            format(id);
            return 0;
        }
        if (w == 'V') {
            SendMessage(h, WM_PASTE, 0, 0);
            return 0;
        }
    }
    return CallWindowProc(original, h, m, w, l);
}

wstring exe;

bool startup(bool toggle) {
    HKEY key;
    if (RegOpenKeyEx(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
                     KEY_QUERY_VALUE | (toggle ? KEY_SET_VALUE : 0), &key))
        return false;
    bool on = RegQueryValueEx(key, L"DeskNotes", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
    if (toggle) {
        auto cmd = L"\"" + exe + L"\"";
        LONG err =
            on ? RegDeleteValue(key, L"DeskNotes")
               : RegSetValueEx(key, L"DeskNotes", 0, REG_SZ, (BYTE *)cmd.c_str(), (cmd.size() + 1) * 2);
        if (err)
            MessageBox(host, L"Could not change the Windows startup setting.", L"DeskNotes", MB_ICONERROR);
    }
    RegCloseKey(key);
    return on;
}

void showAbout() {
    MSGBOXPARAMSW box{};
    box.cbSize = sizeof(box);
    box.hwndOwner = host;
    box.hInstance = app;
    box.lpszCaption = L"About Fergo DeskNotes";
    box.lpszText = L"Fergo DeskNotes\nVersion 1.2\n\n\u00A9 2026 Fernando Birck (Fergo)";
    box.dwStyle = MB_OK | MB_USERICON;
    box.lpszIcon = MAKEINTRESOURCEW(101);
    MessageBoxIndirectW(&box);
}

void menu() {
    HMENU pop = CreatePopupMenu();
    AppendMenu(pop, 0, Show, L"Show Desktop");
    AppendMenu(pop, 0, ClearStriked, L"Clear striked lines");
    AppendMenu(pop, 0, OpenFolder, L"Open Note Folder");
    AppendMenu(pop, MF_SEPARATOR, 0, nullptr);
    AppendMenu(pop, 0, Color, L"Note Color...");
    AppendMenu(pop, 0, Font, L"Font...");
    AppendMenu(pop, 0, FontColor, L"Font Color...");
    AppendMenu(pop, 0, Smaller, L"Decrease Font Size\tCtrl+-");
    AppendMenu(pop, 0, Larger, L"Increase Font Size\tCtrl++");
    AppendMenu(pop, 0, Reset, L"Reset Position");
#ifndef DESKNOTES_DEBUG
    AppendMenu(pop, startup(false) ? MF_CHECKED : 0, Startup, L"Start with Windows");
#endif
    AppendMenu(pop, MF_SEPARATOR, 0, nullptr);
    AppendMenu(pop, 0, About, L"About...");
    AppendMenu(pop, 0, Quit, L"Exit");
    POINT p;
    GetCursorPos(&p);
    // A foreground owner lets the tray menu close when the user clicks elsewhere.
    SetForegroundWindow(host);
    int id = TrackPopupMenu(pop, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, host, nullptr);
    DestroyMenu(pop);
    PostMessage(host, WM_NULL, 0, 0);
    if (id == About)
        showAbout();
    if (id == Quit)
        SendMessage(host, WM_CLOSE, 0, 0);
    if (id == OpenFolder)
        ShellExecute(host, L"open", dir.c_str(), nullptr, nullptr, SW_NORMAL);
    if (id == Startup)
        startup(true);
    if (id == Show)
        PostMessage(host, WM_COMMAND, Show, 0);
    if (!IsWindow(note))
        return;
    if (id == ClearStriked)
        clearStrikedLines();
    if (id == Reset) {
        place(true);
        geometry();
    }
    if (id == Font)
        pickFont();
    if (id == Smaller || id == Larger)
        setFontSize(pt + (id == Larger ? 1 : -1));
    if (id == Color || id == FontColor) {
        static COLORREF custom[16] = {RGB(255, 242, 169), RGB(200, 243, 215), RGB(203, 230, 255),
                                      RGB(255, 213, 228)};
        CHOOSECOLOR c{};
        c.lStructSize = sizeof(c);
        c.hwndOwner = host;
        c.lpCustColors = custom;
        c.rgbResult = id == FontColor ? ink : paper;
        c.Flags = CC_RGBINIT | CC_FULLOPEN;
        if (ChooseColor(&c)) {
            if (id == FontColor) {
                ink = c.rgbResult;
                put(L"FontColor", ink);
                style(pt);
                changed();
                return;
            }
            paper = c.rgbResult;
            put(L"Color", paper);
            SendMessage(edit, EM_SETBKGNDCOLOR, 0, paper);
            InvalidateRect(note, nullptr, TRUE);
        }
    }
}

// Measure from the right edge so hit boxes follow the toolbar as the note resizes.
int button(int x, int y, int width) {
    int d = width - px(7) - x;
    return y >= px(6) && y < px(33) && d >= 0 && d < 5 * px(28) ? 5 - d / px(28) : 0;
}

LRESULT CALLBACK noteProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    // Edge bits combine for corners (left 1, right 2, top 4, bottom 8). A value of 16 moves the note.
    static int drag = 0;
    static RECT initial;
    static POINT start;
    RECT r;
    GetClientRect(h, &r);
    int x = short(LOWORD(l)), y = short(HIWORD(l)), b = px(6);
    int edge = (x < b ? 1 : x >= r.right - b ? 2 : 0) | (y < b ? 4 : y >= r.bottom - b ? 8 : 0);
    int btn = button(x, y, r.right);
    switch (m) {
    case WM_COMMAND:
        if (HIWORD(w) == EN_CHANGE)
            changed();
        return 0;
    case WM_SIZE:
        if (edit)
            MoveWindow(edit, px(13), px(36), max(1, int(LOWORD(l)) - px(26)), max(1, int(HIWORD(l)) - px(50)),
                       TRUE);
        return 0;
    case WM_LBUTTONDOWN:
        if (!edge && btn) {
            if (btn == 5)
                menu();
            else
                format(btn);
            return 0;
        }
        drag = edge ? edge : 16;
        GetCursorPos(&start);
        GetWindowRect(h, &initial);
        // Capture keeps drag events coming even when the pointer leaves the note.
        SetCapture(h);
        return 0;
    case WM_MOUSEMOVE: {
        int e = drag ? drag : edge;
        SetCursor(LoadCursor(nullptr, e == 5 || e == 10  ? IDC_SIZENWSE
                                      : e == 6 || e == 9 ? IDC_SIZENESW
                                      : e & 3            ? IDC_SIZEWE
                                      : e & 12           ? IDC_SIZENS
                                      : btn              ? IDC_HAND
                                                         : IDC_SIZEALL));
        if (!drag)
            return 0;
        POINT p;
        GetCursorPos(&p);
        LONG dx = p.x - start.x, dy = p.y - start.y;
        RECT a = initial;
        if (drag == 16)
            OffsetRect(&a, dx, dy);
        if (drag & 1)
            a.left = min(a.left + dx, a.right - px(210));
        if (drag & 2)
            a.right = max(a.right + dx, a.left + px(210));
        if (drag & 4)
            a.top = min(a.top + dy, a.bottom - px(130));
        if (drag & 8)
            a.bottom = max(a.bottom + dy, a.top + px(130));
        MapWindowPoints(nullptr, GetParent(h), (POINT *)&a, 2);
        MoveWindow(h, a.left, a.top, a.right - a.left, a.bottom - a.top, TRUE);
        return 0;
    }
    case WM_LBUTTONUP:
        if (drag)
            ReleaseCapture();
        return 0;
    // Save geometry once per drag, including when another window takes capture.
    case WM_CAPTURECHANGED:
        drag = 0;
        geometry();
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        HBRUSH bg = CreateSolidBrush(paper);
        FillRect(dc, &r, bg);
        DeleteObject(bg);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, failed ? RGB(185, 30, 20) : RGB(99, 83, 39));
        auto old = SelectObject(dc, fontUI);
        RECT t{px(12), px(5), r.right - px(148), px(33)};
        DrawText(dc, failed ? L"Error!" : grip, -1, &t, DT_VCENTER | DT_SINGLELINE);
        const wchar_t *labels[] = {L"B", L"I", L"S", L"\u2022", L"\u22ef"};
        for (int i = 0; i < 5; i++) {
            t.left = r.right - px(7) - (5 - i) * px(28);
            t.right = t.left + px(28);
            DrawText(dc, labels[i], -1, &t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        SelectObject(dc, old);
        for (int i = 3; i <= 9; i += 3)
            for (int j = 3; j + i <= 12; j += 3)
                SetPixel(dc, r.right - px(i), r.bottom - px(j), RGB(142, 125, 83));
        EndPaint(h, &ps);
        return 0;
    }
    case WM_DESTROY:
        save();
        note = edit = nullptr;
        // Only recreate the desktop child if the app itself is still running.
        if (!closing)
            SetTimer(host, 2, 1500, nullptr);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

void addIcon() {
    tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    Shell_NotifyIcon(NIM_ADD, &tray);
}

LRESULT CALLBACK controller(HWND h, UINT m, WPARAM w, LPARAM l) {
    // Explorer discards tray icons when it recreates the taskbar.
    if (restartMsg && m == restartMsg) {
        addIcon();
        attach();
        return 0;
    }
    switch (m) {
    case iconMsg:
        if (l == WM_RBUTTONUP)
            menu();
        if (l == WM_LBUTTONUP)
            PostMessage(h, WM_COMMAND, Show, 0);
        return 0;
    case WM_COMMAND:
        if (w == Show) {
            IShellDispatch *shell = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_Shell, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&shell)))) {
                shell->MinimizeAll();
                shell->Release();
            }
            // Let Explorer finish minimizing windows before focusing the editor.
            SetTimer(h, 3, 350, nullptr);
        }
        return 0;
    case WM_TIMER:
        if (w == 1)
            save();
        if (w == 2)
            attach();
        if (w == 3) {
            KillTimer(h, 3);
            if (edit)
                SetFocus(edit);
        }
        return 0;
    case WM_DISPLAYCHANGE:
        SetTimer(h, 2, 800, nullptr);
        return 0;
    case WM_QUERYENDSESSION:
        save();
        return TRUE;
    case WM_CLOSE:
        if (!save() && MessageBox(h, L"Could not save the note. Exit and lose your changes?", L"DeskNotes",
                                  MB_YESNO | MB_DEFBUTTON2) != IDYES)
            return 0;
        closing = true;
        if (note)
            DestroyWindow(note);
        Shell_NotifyIcon(NIM_DELETE, &tray);
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

// Migrate each file independently so an interrupted upgrade can resume without overwriting newer data.
bool migrateFile(const wstring &oldPath, const wstring &newPath) {
    if (GetFileAttributesW(newPath.c_str()) != INVALID_FILE_ATTRIBUTES)
        return true;
    if (GetLastError() != ERROR_FILE_NOT_FOUND)
        return false;
    return MoveFileW(oldPath.c_str(), newPath.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
    app = instance;
    SetProcessDPIAware();
    OleInitialize(nullptr);
    HANDLE mutex = CreateMutex(nullptr, FALSE, instanceName);
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS)
        return 0;
    wchar_t path[MAX_PATH];
    GetModuleFileName(nullptr, path, MAX_PATH);
    exe = path;
    // Windows may launch us from another directory. Keep all files beside the executable.
    dir = exe.substr(0, exe.find_last_of(L"\\/") + 1);
    ini = dir + L"config.ini";
    txt = dir + L"notes.txt";
    rtf = dir + L"notes.rtf";
    if (!migrateFile(dir + L"nota.txt", txt) || !migrateFile(dir + L"nota.rtf", rtf)) {
        MessageBox(nullptr, L"Could not migrate the note files. Check the folder permissions and try again.",
                   L"DeskNotes", MB_ICONERROR);
        CloseHandle(mutex);
        OleUninitialize();
        return 1;
    }
    paper = setting(L"Color", paper);
    ink = setting(L"FontColor", ink);
    GetPrivateProfileStringW(L"Note", L"FontName", L"Segoe UI", face, LF_FACESIZE, ini.c_str());
    pt = clamp(setting(L"FontSize", 12), minPt, maxPt);
    dpi = GetDpiForSystem();
    fontUI = CreateFont(-px(15), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                        L"Segoe UI");
    LoadLibrary(L"Msftedit.dll");
    WNDCLASS wc{};
    wc.hInstance = app;
    wc.lpfnWndProc = controller;
    wc.lpszClassName = L"DeskNotesHost";
    RegisterClass(&wc);
    wc.lpfnWndProc = noteProc;
    wc.lpszClassName = L"DeskNote";
    wc.style = CS_HREDRAW | CS_VREDRAW;
    RegisterClass(&wc);
    host = CreateWindowEx(WS_EX_TOOLWINDOW, L"DeskNotesHost", L"DeskNotes", WS_POPUP, 0, 0, 0, 0, nullptr,
                          nullptr, app, nullptr);
    restartMsg = RegisterWindowMessage(L"TaskbarCreated");
    tray.cbSize = sizeof(tray);
    tray.hWnd = host;
    tray.uID = 1;
    tray.uCallbackMessage = iconMsg;
    tray.hIcon = (HICON)LoadImageW(app, MAKEINTRESOURCEW(101), IMAGE_ICON, 16, 16, 0);
    lstrcpy(tray.szTip, trayName);
    addIcon();
    attach();
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0) > 0) {
        if (msg.hwnd == edit && msg.message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) &&
            !(GetKeyState(VK_MENU) & 0x8000)) {
            const auto key = msg.wParam;
            // Handle main keyboard and keypad shortcuts before TranslateMessage generates text.
            if (key == VK_OEM_PLUS || key == VK_ADD || key == VK_OEM_MINUS || key == VK_SUBTRACT) {
                setFontSize(pt + ((key == VK_OEM_PLUS || key == VK_ADD) ? 1 : -1));
                continue;
            }
        }
        // Skip character generation for shortcuts already handled by the editor.
        if (!(msg.hwnd == edit && msg.message == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) &&
              (msg.wParam == 'B' || msg.wParam == 'I' || msg.wParam == 'V' || msg.wParam == 'S' ||
               msg.wParam == 'L' || msg.wParam == VK_RETURN)))
            TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    DestroyIcon(tray.hIcon);
    DeleteObject(fontUI);
    CloseHandle(mutex);
    OleUninitialize();
    return msg.wParam;
}
