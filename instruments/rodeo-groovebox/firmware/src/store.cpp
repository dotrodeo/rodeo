// Saving and loading. See store.h.
#include "store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "daisy_seed.h"
#include "fatfs.h"
#include "params.h"
#include "samples.h"

namespace store
{
namespace
{
// The SD card's DMA reaches the SDRAM but not DTCM, where statics live
constexpr size_t kBuf = 16 * 1024;
char             buf[kBuf] DSY_SDRAM_BSS;
FIL              file DSY_SDRAM_BSS;

void Path(int slot, char* out, size_t n, bool dir_only = false)
{
    if(dir_only)
        snprintf(out, n, "%sgroovebox", samples::Root());
    else
        snprintf(out, n, "%sgroovebox/%d.txt", samples::Root(), slot);
}

int TrackByName(const char* name)
{
    for(int t = 0; t < seq::kTracks; t++)
        if(!strcmp(name, seq::TrackName(t)))
            return t;
    return -1;
}

// One line, at most n bytes, from s into line; returns where the next starts
const char* NextLine(const char* s, char* line, size_t n)
{
    size_t k = 0;
    while(*s && *s != '\n')
    {
        if(k + 1 < n && *s != '\r')
            line[k++] = *s;
        s++;
    }
    line[k] = 0;
    return *s ? s + 1 : s;
}

void ReadPattern(char* rest, seq::Sequencer& s)
{
    char* save = nullptr;
    char* tok  = strtok_r(rest, " ", &save);
    int   t    = tok ? TrackByName(tok) : -1;
    tok        = strtok_r(nullptr, " ", &save);
    int pat    = tok ? atoi(tok) - 1 : -1;
    tok        = strtok_r(nullptr, " ", &save);
    int len    = tok ? atoi(tok) : 0;
    if(t < 0 || pat < 0 || pat >= seq::kPatterns || len < 1 || len > seq::kSteps)
        return;
    seq::Pattern p;
    p.len = (uint8_t)len;
    for(int i = 0; i < seq::kSteps; i++)
    {
        tok = strtok_r(nullptr, " ", &save);
        if(!tok)
            break;
        int n = 0, v = 100, g = 4, f = 0, m0 = 0, m1 = 0, x[8] = {};
        int got;
        if(t == seq::kDrums) // then the lanes' velocities
            got = sscanf(tok, "%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d", &n, &v, &g, &f, &x[0], &x[1], &x[2], &x[3],
                         &x[4], &x[5], &x[6], &x[7]);
        else // the chord track: two more notes, then three velocities
            got = sscanf(tok, "%d:%d:%d:%d:%d:%d:%d:%d:%d", &n, &v, &g, &f, &m0, &m1, &x[0], &x[1], &x[2]);
        for(int k = 0; k < seq::kLanes; k++)
            p.s[i].vels[k] = (uint8_t)(x[k] > 0 && x[k] < 128 ? x[k] : 0);
        if(t == seq::kChords && n > 0 && got <= 4)
        {
            // Before 2026-12-01 a chord step was a root, played as the track's
            // shape: it becomes the shape's notes
            int notes[seq::kChordMax] = {};
            int k = seq::ChordNotes(params::Get(params::Id(seq::kChords, params::kChord)), n, notes);
            n = notes[0], m0 = k > 1 ? notes[1] : 0, m1 = k > 2 ? notes[2] : 0;
        }
        p.s[i].more[0] = (uint8_t)(t == seq::kChords && m0 > 0 && m0 < 128 ? m0 : 0);
        p.s[i].more[1] = (uint8_t)(t == seq::kChords && m1 > 0 && m1 < 128 ? m1 : 0);
        p.s[i].note  = (uint8_t)(n < 0 ? 0 : n > 255 ? 255 : n);
        p.s[i].vel   = (uint8_t)(v < 1 ? 1 : v > 127 ? 127 : v);
        p.s[i].gate  = (uint8_t)(g < 1 ? 1 : g > seq::kGateMax ? seq::kGateMax : g);
        p.s[i].flags = (uint8_t)(f & (seq::kAccent | seq::kTie));
    }
    s.Load(t, pat, p);
}
} // namespace

bool Save(int slot, const seq::Sequencer& s)
{
    if(slot < 1 || slot > kSlots || !samples::GetStats().card)
        return false;
    size_t n = 0;
    auto   add = [&](const char* fmt, auto... args) {
        if(n < kBuf)
            n += snprintf(buf + n, kBuf - n, fmt, args...);
    };
    add("# rodeo-groovebox, slot %d\n", slot);
    for(int i = 0; i < params::Count(); i++)
    {
        const rodeo::HostParam& p = params::Table()[i];
        if(p.id == params::kTrack || p.id == params::kPage || p.id == params::kView)
            continue; // where the panel and the screen are isn't part of the song
        add("%s %d\n", p.key, params::Get(p.id));
    }
    for(int t = 0; t < seq::kTracks; t++)
        for(int k = 0; k < seq::kPatterns; k++)
        {
            const seq::Pattern& p = s.Get(t, k);
            add("pattern %s %d %d", seq::TrackName(t), k + 1, p.len);
            for(const seq::Step& st : p.s)
            {
                if(st.note == 0)
                    add(" 0");
                else if(t == seq::kChords)
                    add(" %d:%d:%d:%d:%d:%d:%d:%d:%d", st.note, st.vel, st.gate, st.flags, st.more[0], st.more[1],
                        st.vels[0], st.vels[1], st.vels[2]);
                else if(t == seq::kDrums)
                    add(" %d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d:%d", st.note, st.vel, st.gate, st.flags, st.vels[0],
                        st.vels[1], st.vels[2], st.vels[3], st.vels[4], st.vels[5], st.vels[6], st.vels[7]);
                else
                    add(" %d:%d:%d:%d", st.note, st.vel, st.gate, st.flags);
            }
            add("\n");
        }
    if(n >= kBuf)
        return false;

    char path[48];
    Path(slot, path, sizeof path, true);
    f_mkdir(path); // there already, most times
    Path(slot, path, sizeof path);
    if(f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
        return false;
    UINT wrote = 0;
    bool ok    = f_write(&file, buf, n, &wrote) == FR_OK && wrote == n;
    return f_close(&file) == FR_OK && ok;
}

bool Load(int slot, seq::Sequencer& s)
{
    if(slot < 1 || slot > kSlots || !samples::GetStats().card)
        return false;
    char path[48];
    Path(slot, path, sizeof path);
    if(f_open(&file, path, FA_READ) != FR_OK)
        return false;
    UINT got = 0;
    bool ok  = f_read(&file, buf, kBuf - 1, &got) == FR_OK;
    f_close(&file);
    if(!ok)
        return false;
    buf[got] = 0;

    for(int t = 0; t < seq::kTracks; t++) // what the file leaves out is empty
        for(int k = 0; k < seq::kPatterns; k++)
            s.Load(t, k, seq::Pattern());
    char        line[256];
    const char* at = buf;
    while(*at)
    {
        at = NextLine(at, line, sizeof line);
        if(line[0] == '#' || line[0] == 0)
            continue;
        char* space = strchr(line, ' ');
        if(!space)
            continue;
        *space = 0;
        if(!strcmp(line, "pattern"))
        {
            ReadPattern(space + 1, s);
            continue;
        }
        for(int i = 0; i < params::Count(); i++)
            if(!strcmp(line, params::Table()[i].key))
            {
                int v = atoi(space + 1);
                // Saved before the rate went continuous (2026-12-02): a division's
                // index, 0..10, where now each is 100 apart
                if(strstr(line, ".lforate") && v <= 10)
                    v *= 100;
                params::Set(params::Table()[i].id, v);
                break;
            }
    }
    return true;
}
} // namespace store
