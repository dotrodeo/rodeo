// Saving and loading on the card. See store.h; the text is store_text.cpp's.
#include "store.h"

#include <stdio.h>
#include <string.h>
#include "daisy_seed.h"
#include "fatfs.h"
#include "params.h"
#include "samples.h"

namespace store
{
namespace
{
// The SD card's DMA reaches the SDRAM but not DTCM, where statics live. The
// autosave has its own buffer and file, so a save by hand can come while it's
// part way through.
constexpr size_t kBuf = 160 * 1024; // 32 patterns of up to 64 steps
alignas(32) char buf[kBuf] DSY_SDRAM_BSS;
alignas(32) char auto_buf[kBuf] DSY_SDRAM_BSS;
FIL              file DSY_SDRAM_BSS;
FIL              auto_file DSY_SDRAM_BSS;

uint32_t loads = 0;

void Dir(char* out, size_t n)
{
    snprintf(out, n, "%sgroovebox", samples::Root());
}

void Path(const char* name, char* out, size_t n)
{
    snprintf(out, n, "%sgroovebox/%s", samples::Root(), name);
}

bool Card()
{
    return samples::GetStats().card;
}

bool WriteFile(const char* path, const char* data, size_t n)
{
    if(f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
        return false;
    UINT wrote = 0;
    bool ok    = f_write(&file, data, n, &wrote) == FR_OK && wrote == n;
    return f_close(&file) == FR_OK && ok;
}

bool ReadFile(const char* path, seq::Sequencer& s)
{
    if(f_open(&file, path, FA_READ) != FR_OK)
        return false;
    UINT got = 0;
    bool ok  = f_read(&file, buf, kBuf - 1, &got) == FR_OK;
    f_close(&file);
    if(!ok)
        return false;
    buf[got] = 0;
    Parse(buf, s);
    loads++;
    return true;
}

// The autosave
enum class Auto : uint8_t
{
    kIdle,
    kWriting,
};
Auto     state       = Auto::kIdle;
uint32_t seen        = 0;     // what the state looked like last time round
uint32_t saved       = 0;     // and when it was last saved
bool     have_seen   = false;
uint32_t changed_at  = 0;
size_t   auto_len    = 0, auto_at = 0;
uint32_t auto_sig    = 0;
bool     said_failed = false;
constexpr uint32_t kQuietMs = 2000; // after the last edit
constexpr size_t   kPiece   = 4096; // written each time round

// Everything an edit changes, folded into one number
uint32_t Signature(const seq::Sequencer& s)
{
    uint32_t h = params::Rev() * 2654435761u;
    for(int t = 0; t < seq::kTracks; t++)
    {
        h = h * 31 + s.Rev(t);
        h = h * 31 + (uint32_t)s.PatternOf(t) * 2 + (s.Muted(t) ? 1 : 0);
    }
    return h;
}

const char* Failed()
{
    if(said_failed)
        return nullptr;
    said_failed = true;
    return "autosave failed: is there a card?";
}
} // namespace

bool Save(int slot, const seq::Sequencer& s)
{
    if(slot < 1 || slot > kSlots || !Card())
        return false;
    size_t n = Format(buf, kBuf, s);
    if(!n)
        return false;
    char path[48], name[16];
    Dir(path, sizeof path);
    f_mkdir(path); // there already, most times
    snprintf(name, sizeof name, "%d.txt", slot);
    Path(name, path, sizeof path);
    return WriteFile(path, buf, n);
}

bool Load(int slot, seq::Sequencer& s)
{
    if(slot < 1 || slot > kSlots || !Card())
        return false;
    char path[48], name[16];
    snprintf(name, sizeof name, "%d.txt", slot);
    Path(name, path, sizeof path);
    return ReadFile(path, s);
}

bool LoadCurrent(seq::Sequencer& s)
{
    if(!Card())
        return false;
    char path[48];
    // current.tmp is there alone only if the power went between the autosave's
    // last two steps: it's whole then
    for(const char* name : {"current.txt", "current.tmp"})
    {
        Path(name, path, sizeof path);
        if(ReadFile(path, s))
        {
            seen = saved = Signature(s), have_seen = true;
            return true;
        }
    }
    if(Load(1, s))
    {
        seen = saved = Signature(s), have_seen = true;
        return true;
    }
    return false;
}

uint32_t Loads()
{
    return loads;
}

const char* Autosave(const seq::Sequencer& s, uint32_t now)
{
    if(state == Auto::kIdle)
    {
        uint32_t sig = Signature(s);
        if(!have_seen)
        {
            seen = saved = sig, have_seen = true;
            return nullptr;
        }
        if(sig != seen)
        {
            seen       = sig;
            changed_at = now;
            return nullptr;
        }
        if(sig == saved || now - changed_at < kQuietMs)
            return nullptr;
        if(!Card())
        {
            saved = sig; // until the next edit
            return Failed();
        }
        auto_len = Format(auto_buf, kBuf, s);
        auto_sig = sig;
        char path[48];
        Dir(path, sizeof path);
        f_mkdir(path);
        Path("current.tmp", path, sizeof path);
        if(!auto_len || f_open(&auto_file, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
        {
            saved = sig;
            return Failed();
        }
        auto_at = 0;
        state   = Auto::kWriting;
        return nullptr;
    }

    // Writing: a piece at a time
    size_t n     = auto_len - auto_at < kPiece ? auto_len - auto_at : kPiece;
    UINT   wrote = 0;
    if(n > 0)
    {
        if(f_write(&auto_file, auto_buf + auto_at, n, &wrote) != FR_OK || wrote != n)
        {
            f_close(&auto_file);
            state = Auto::kIdle;
            saved = auto_sig;
            return Failed();
        }
        auto_at += n;
        return nullptr;
    }
    // All of it: then the new file takes the old one's place
    state = Auto::kIdle;
    char tmp[48], cur[48];
    Path("current.tmp", tmp, sizeof tmp);
    Path("current.txt", cur, sizeof cur);
    if(f_close(&auto_file) != FR_OK)
    {
        saved = auto_sig;
        return Failed();
    }
    f_unlink(cur);
    if(f_rename(tmp, cur) != FR_OK)
    {
        saved = auto_sig;
        return Failed();
    }
    saved       = auto_sig;
    said_failed = false;
    return nullptr;
}
} // namespace store
