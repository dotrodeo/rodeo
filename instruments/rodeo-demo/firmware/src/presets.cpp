// Presets. See presets.h.
#include "presets.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "daisy_seed.h"
#include "fatfs.h"
#include "preset_text.h"
#include "samples.h"

namespace presets
{
namespace
{
constexpr int    kMax      = 64;
constexpr size_t kFileSize = 2048; // more than any preset needs; the rest is ignored

struct Preset : Text
{
    char name[32]; // the file's name without .txt, cut to fit
    char file[64]; // the file's name, for saving over it or removing it
};

Preset presets[kMax];
int    n_presets = 0;
char   problems[512];
const char* missing = nullptr;

// FatFS goes through these, so the SDMMC's DMA can reach them (not DTCM)
FIL      file DSY_SDRAM_BSS;
DIR      dir DSY_SDRAM_BSS;
FILINFO  info DSY_SDRAM_BSS;
alignas(32) char text[kFileSize + 1] DSY_SDRAM_BSS;

void Problem(int line, const char* s, void* ctx)
{
    size_t n = strlen(problems);
    if(n < sizeof problems - 1)
        snprintf(problems + n, sizeof problems - n, "  %s, line %d: can't read \"%s\"\r\n",
                 (const char*)ctx, line, s);
}

// In name order, as the kits are. Returns where `follow` ended up.
int Sort(int follow = -1)
{
    for(int i = 1; i < n_presets; i++)
        for(int j = i; j > 0 && strcasecmp(presets[j - 1].name, presets[j].name) > 0; j--)
        {
            Preset t       = presets[j];
            presets[j]     = presets[j - 1];
            presets[j - 1] = t;
            if(follow == j)
                follow = j - 1;
            else if(follow == j - 1)
                follow = j;
        }
    return follow;
}

void Dir(char* path, size_t n)
{
    snprintf(path, n, "%spresets", samples::Root());
}

bool IsTxt(const char* name)
{
    size_t n = strlen(name);
    return n > 4 && !strcasecmp(name + n - 4, ".txt") && name[0] != '.';
}
} // namespace

int Load()
{
    n_presets   = 0;
    problems[0] = 0;
    char path[160];
    Dir(path, sizeof path);
    if(f_opendir(&dir, path) != FR_OK)
        return 0;
    while(f_readdir(&dir, &info) == FR_OK && info.fname[0] && n_presets < kMax)
    {
        if(info.fattrib & (AM_DIR | AM_HID | AM_SYS) || !IsTxt(info.fname))
            continue;
        Preset& pr = presets[n_presets];
        pr         = Preset();
        strncpy(pr.name, info.fname, sizeof pr.name - 1);
        pr.name[sizeof pr.name - 1] = 0;
        strncpy(pr.file, info.fname, sizeof pr.file - 1);
        pr.file[sizeof pr.file - 1] = 0;
        char* dot = strrchr(pr.name, '.');
        if(dot && !strcasecmp(dot, ".txt"))
            *dot = 0;

        char file_path[160];
        snprintf(file_path, sizeof file_path, "%.95s/%.63s", path, info.fname);
        UINT got = 0;
        if(f_open(&file, file_path, FA_READ) != FR_OK)
            continue;
        bool ok = f_read(&file, text, kFileSize, &got) == FR_OK;
        f_close(&file);
        if(!ok)
            continue;
        text[got] = 0;
        Parse(text, pr, Problem, pr.name);
        n_presets++;
    }
    f_closedir(&dir);
    Sort();
    return n_presets;
}

int Count()
{
    return n_presets;
}

const char* Name(int i)
{
    return i >= 0 && i < n_presets ? presets[i].name : "";
}

unsigned Apply(int i, synth::Params& p, unsigned live)
{
    if(i < 0 || i >= n_presets)
        return 0;
    const Preset& pr = presets[i];
    synth::Params was = p;
    p                 = pr.p;
    // The pots' parameters the preset leaves out stay where the pots have them
    unsigned keep = live & ~pr.pots;
    if(keep & kCutoff)
        p.cutoff = was.cutoff;
    if(keep & kResonance)
        p.resonance = was.resonance;
    if(keep & kEnv)
        p.env_amount = was.env_amount;
    if(keep & kDrive)
        p.drive = was.drive;
    if(keep & kAttack)
        p.attack = was.attack;
    if(keep & kDecay)
        p.decay = was.decay;
    if(keep & kSustain)
        p.sustain = was.sustain;
    if(keep & kRelease)
        p.release = was.release;
    p.sound = was.sound;
    missing = pr.sound[0] ? pr.sound : nullptr;
    if(pr.sound[0])
    {
        char want[32];
        Squash(want, pr.sound, sizeof want);
        for(int s = 0; s < samples::Sounds(); s++)
        {
            char have[32];
            Squash(have, samples::GetSound(s).name, sizeof have);
            if(!strcmp(want, have))
            {
                p.sound = s;
                missing = nullptr;
                break;
            }
        }
    }
    if(samples::Sounds() == 0)
        p.layer = synth::Layer::Synth; // nothing to sample
    return pr.pots;
}

int Find(const char* name)
{
    for(int i = 0; i < n_presets; i++)
        if(!strcasecmp(presets[i].name, name))
            return i;
    return -1;
}

int Save(const char* name, const synth::Params& p, const char** error)
{
    const char* e = nullptr;
    int         at = Find(name);
    char        dir_path[160], tmp[200], path[200];
    size_t      len = 0;
    UINT        wrote = 0;
    if(!ValidName(name))
        e = "a preset's name is 1 to 31 characters, none of \\ / : * ? \" < > | # ;";
    else if(!samples::GetStats().card)
        e = "no SD card";
    else if(at < 0 && n_presets >= kMax)
        e = "the card has as many presets as Rodeo reads (64)";
    if(e)
    {
        if(error)
            *error = e;
        return -1;
    }

    const char* sound = p.sound < samples::Sounds() ? samples::GetSound(p.sound).name : "";
    len = Format(p, sound, text, kFileSize);
    if(len == 0)
        e = "the preset didn't fit in its file";
    if(!e)
    {
        Dir(dir_path, sizeof dir_path);
        f_mkdir(dir_path); // there already, most times
        // Written beside it first, so a failed write leaves the old one whole.
        // A name starting with a dot is never read as a preset.
        snprintf(tmp, sizeof tmp, "%s/.saving", dir_path);
        snprintf(path, sizeof path, "%s/%s", dir_path, at >= 0 ? presets[at].file : name);
        if(at < 0)
            strncat(path, ".txt", sizeof path - strlen(path) - 1);
        if(f_open(&file, tmp, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
            e = "can't write to the card";
        else
        {
            bool ok = f_write(&file, text, (UINT)len, &wrote) == FR_OK && wrote == len;
            if(f_close(&file) != FR_OK || !ok)
                e = "can't write to the card (full?)";
        }
    }
    if(!e)
    {
        f_unlink(path); // there, if this saves over a preset
        if(f_rename(tmp, path) != FR_OK)
            e = "can't name the preset's file";
    }
    if(e)
    {
        f_unlink(tmp);
        if(error)
            *error = e;
        return -1;
    }

    // The list as Load() would have it, without reading the card again
    if(at < 0)
    {
        at = n_presets++;
        presets[at] = Preset();
        snprintf(presets[at].file, sizeof presets[at].file, "%s.txt", name);
    }
    Preset& pr = presets[at];
    char    file_name[64];
    strcpy(file_name, pr.file);
    pr = Preset();
    strcpy(pr.file, file_name);
    strncpy(pr.name, name, sizeof pr.name - 1);
    text[len] = 0;
    Parse(text, pr, nullptr, nullptr);
    return Sort(at);
}

bool Remove(int i, const char** error)
{
    const char* e = nullptr;
    char        path[200];
    if(i < 0 || i >= n_presets)
        e = "no such preset";
    else if(!samples::GetStats().card)
        e = "no SD card";
    else
    {
        Dir(path, sizeof path);
        size_t k = strlen(path);
        snprintf(path + k, sizeof path - k, "/%s", presets[i].file);
        if(f_unlink(path) != FR_OK)
            e = "can't remove its file";
    }
    if(e)
    {
        if(error)
            *error = e;
        return false;
    }
    for(int j = i; j < n_presets - 1; j++)
        presets[j] = presets[j + 1];
    n_presets--;
    return true;
}

const char* MissingSound()
{
    return missing;
}

const char* Problems()
{
    return problems;
}
} // namespace presets
