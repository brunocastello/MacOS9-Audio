/* Sound Tree: writes what Mac OS 9's Name Registry holds for the I/O controller (mac-io) and everything
 * under it to a text file on the desktop. Reads only. Written with the help of Claude (Anthropic). */
#include <Quickdraw.h>
#include <Fonts.h>
#include <Windows.h>
#include <Menus.h>
#include <TextEdit.h>
#include <Dialogs.h>
#include <Events.h>
#include <Files.h>
#include <Folders.h>
#include <Script.h>
#include <NameRegistry.h>

static short gFile = 0;
static char gLine[700];
static int gLen = 0;
static void Put(const char *s) { while (*s && gLen < 690) gLine[gLen++] = *s++; }
static void PutHex(UInt8 b) { static const char h[] = "0123456789ABCDEF"; if (gLen < 689) { gLine[gLen++] = h[b >> 4]; gLine[gLen++] = h[b & 15]; } }
static void PutNum(long v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 11); while (n && gLen < 690) gLine[gLen++] = t[--n]; }
static void End(void) { long n; gLine[gLen++] = '\r'; n = gLen; (void)FSWrite(gFile, &n, gLine); gLen = 0; }

static int Has(const char *s, const char *part)
{
    int i, j;
    for (i = 0; s[i]; i++) {
        for (j = 0; part[j] && s[i + j] == part[j]; j++) {}
        if (!part[j]) return 1;
    }
    return 0;
}

static void Properties(const RegEntryID *entry)
{
    RegPropertyIter cookie;
    static char name[kRegMaximumPropertyNameLength + 1];
    Boolean done = false;
    static UInt8 value[1024];
    if (RegistryPropertyIterateCreate(entry, &cookie) != noErr) return;
    while (RegistryPropertyIterate(&cookie, name, &done) == noErr && !done) {
        RegPropertyValueSize size = 0, got;
        long i, shown;
        int text = 1;
        if (RegistryPropertyGetSize(entry, name, &size) != noErr) continue;
        got = size > sizeof(value) ? sizeof(value) : size;
        Put("    "); Put(name); Put(" ["); PutNum(size); Put("]");
        if (size <= sizeof(value) && RegistryPropertyGet(entry, name, value, &got) == noErr) {
            shown = got > 96 ? 96 : got;
            Put(" ");
            for (i = 0; i < shown; i++) { PutHex(value[i]); if ((i & 3) == 3) Put(" "); }
            for (i = 0; i < shown; i++)
                if (value[i] && (value[i] < 32 || value[i] > 126)) text = 0;
            if (text && shown > 1 && value[0]) {
                Put(" \"");
                for (i = 0; i < shown && gLen < 688; i++) gLine[gLen++] = value[i] ? value[i] : '|';
                Put("\"");
            }
        }
        End();
    }
    (void)RegistryPropertyIterateDispose(&cookie);
}

static long Dump(void)
{
    RegEntryIter cookie;
    RegEntryID entry;
    RegEntryIterationOp op = kRegIterSubTrees;
    Boolean done = false;
    static char path[512];
    long count = 0;
    if (RegistryEntryIDInit(&entry) != noErr || RegistryEntryIterateCreate(&cookie) != noErr) return 0;
    while (RegistryEntryIterate(&cookie, op, &entry, &done) == noErr && !done) {
        RegPathNameSize size = 0;
        op = kRegIterContinue;
        if (RegistryCStrEntryToPathSize(&entry, &size) == noErr && size < sizeof(path) &&
            RegistryCStrEntryToPath(&entry, path, sizeof(path)) == noErr && Has(path, "mac-io")) {
            Put(path); End();
            Properties(&entry);
            count++;
        }
        (void)RegistryEntryIDDispose(&entry);
    }
    (void)RegistryEntryIterateDispose(&cookie);
    return count;
}

int main(void)
{
    short vRef;
    long dir, count = 0;
    FSSpec spec;
    Rect r;
    WindowPtr w;
    EventRecord e;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(NULL);
    InitCursor();

    if (FindFolder(kOnSystemDisk, kDesktopFolderType, kDontCreateFolder, &vRef, &dir) == noErr) {
        (void)FSMakeFSSpec(vRef, dir, "\pSound Tree", &spec);
        (void)FSpDelete(&spec);
        if (FSpCreate(&spec, 'ttxt', 'TEXT', smSystemScript) == noErr && FSpOpenDF(&spec, fsWrPerm, &gFile) == noErr) {
            count = Dump();
            (void)FSClose(gFile);
            (void)FlushVol(NULL, vRef);
        }
    }

    SetRect(&r, 60, 80, 460, 160);
    w = NewWindow(NULL, &r, "\pSound Tree", true, noGrowDocProc, (WindowPtr)-1L, false, 0);
    SetPort(w);
    TextSize(12);
    MoveTo(16, 30);
    DrawString(count ? "\pSaved: Sound Tree, on the desktop." : "\pNothing could be read or written.");
    MoveTo(16, 52);
    DrawString("\pClick or press a key to quit.");
    FlushEvents(everyEvent, 0);
    while (!(WaitNextEvent(everyEvent, &e, 30, NULL) && (e.what == mouseDown || e.what == keyDown))) {}
    return 0;
}
