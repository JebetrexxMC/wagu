// GTA3Starter: test mod for GTA III AML (official 1.8, libR1.so, armeabi-v7a).
// Shows a help box when AML is working, and has an optional Never Wanted toggle.
// Config: Android/data/com.rockstar.gta3/configs/GTA3Starter.ini
#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>

MYMODCFGNAME(com.thirtyfoxmc.gta3starter, GTA3 Starter, 1.0, ThirtyFoxMC, GTA3Starter)

static void* hGame = nullptr;
static bool bShowMsg = true, bNeverWanted = false;
static int nFrames = 0;
static bool bShown = false;

static void (*SetHelpMessage)(unsigned short*, bool) = nullptr;
static void (*SetMaximumWantedLevel)(int) = nullptr;

static unsigned short wMsg[128];
static void ToWide(const char* s, unsigned short* out, int max)
{
    int i = 0;
    for(; s[i] && i < max - 1; ++i) out[i] = (unsigned char)s[i];
    out[i] = 0;
}

DECL_HOOKv(CGame_Process)
{
    CGame_Process();
    ++nFrames;
    if(bShowMsg && !bShown && nFrames > 300 && SetHelpMessage)
    {
        bShown = true;
        ToWide(bNeverWanted ? "AML is working. GTA3 Starter loaded. Never Wanted is ON."
                            : "AML is working. GTA3 Starter loaded.", wMsg, 128);
        SetHelpMessage(wMsg, false);
    }
    if(bNeverWanted && SetMaximumWantedLevel) SetMaximumWantedLevel(0);
}

extern "C" void OnModLoad()
{
    logger->SetTag("GTA3Starter");
    hGame = aml->GetLibHandle("libR1.so");
    if(!hGame) { logger->Error("libR1.so not found. This mod is for GTA III 1.8."); return; }

    bShowMsg     = cfg->Bind("ShowLoadedMessage", true, "General")->GetBool();
    bNeverWanted = cfg->Bind("NeverWanted", false, "Cheats")->GetBool();
    cfg->Save();

    SET_TO(SetHelpMessage, aml->GetSym(hGame, "_ZN4CHud14SetHelpMessageEPtb"));
    SET_TO(SetMaximumWantedLevel, aml->GetSym(hGame, "_ZN7CWanted21SetMaximumWantedLevelEi"));
    uintptr_t pProcess = aml->GetSym(hGame, "_ZN5CGame7ProcessEv");
    if(!pProcess) { logger->Error("CGame::Process not found."); return; }
    HOOK(CGame_Process, pProcess);
    logger->Info("Loaded. ShowLoadedMessage=%d NeverWanted=%d", bShowMsg, bNeverWanted);
}
