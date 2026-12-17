#pragma once
// GTA III data from the game's main.scm (gta3aml/scm/main_gta3_pal_1.40.txt): DEFINE MISSION table, LOAD_CUTSCENE
// names. Used by the GTA III layer (src/gta3/g3_layer.cpp, the Vice City layer built with MP_G3).
#include <strings.h>

struct G3Mission { int id; const char* script; const char* title; };
static const G3Mission g_G3Missions[] =
{
    { 0, "INTRO", "Intro Movie" },
    { 1, "HEALTH", "Hospital Info Scene" },
    { 2, "WANTED", "Police Station Info Scene" },
    { 3, "RC1", "RC Diablo Destruction" },
    { 4, "RC2", "RC Mafia Massacre" },
    { 5, "RC3", "RC Rumpo Rampage" },
    { 6, "RC4", "RC Casino Calamity" },
    { 7, "T4X4_1", "Patriot Playground" },
    { 8, "T4X4_2", "A Ride In The Park" },
    { 9, "T4X4_3", "Gripped!" },
    { 10, "MAYHEM", "Multistorey Mayhem" },
    { 11, "AMBULAN", "Paramedic" },
    { 12, "FIRETRU", "Firefighter" },
    { 13, "COPCAR", "Vigilante" },
    { 14, "TAXI", "Taxi Driver" },
    { 15, "MEAT1", "The Crook" },
    { 16, "MEAT2", "The Thieves" },
    { 17, "MEAT3", "The Wife" },
    { 18, "MEAT4", "Her Lover" },
    { 19, "EIGHT", "Give Me Liberty and Luigi's Girls" },
    { 20, "LUIGI2", "Don't Spank My Bitch Up" },
    { 21, "LUIGI3", "Drive Misty For Me" },
    { 22, "LUIGI4", "Pump-Action Pimp" },
    { 23, "LUIGI5", "The Fuzz Ball" },
    { 24, "JOEY1", "Mike Lips Last Lunch" },
    { 25, "JOEY2", "Farewell 'Chunky' Lee Chong" },
    { 26, "JOEY3", "Van Heist" },
    { 27, "JOEY4", "Cipriani's Chauffeur" },
    { 28, "JOEY5", "Dead Skunk In The Trunk" },
    { 29, "JOEY6", "The Getaway" },
    { 30, "TONI1", "Taking Out The Laundry" },
    { 31, "TONI2", "The Pick-Up" },
    { 32, "TONI3", "Salvatore's Called A Meeting" },
    { 33, "TONI4", "Triads And Tribulations" },
    { 34, "TONI5", "Blow Fish" },
    { 35, "FRANK1", "Chaperone" },
    { 36, "FRANK2", "Cutting The Grass" },
    { 37, "FRANK21", "Bomb Da Base: Act I" },
    { 38, "FRANK3", "Bomb Da Base: Act II" },
    { 39, "FRANK4", "Last Requests" },
    { 40, "DIABLO1", "Turismo" },
    { 41, "DIABLO2", "I Scream, You Scream" },
    { 42, "DIABLO3", "Trial By Fire" },
    { 43, "DIABLO4", "Big'N'Veiny" },
    { 44, "ASUKA1", "Sayonara Salvatore" },
    { 45, "ASUKA2", "Under Surveillance" },
    { 46, "ASUKA3", "Paparazzi Purge" },
    { 47, "ASUKA4", "Payday For Ray" },
    { 48, "ASUKA5", "Two-Faced Tanner" },
    { 49, "KENJI1", "Kanbu Bust-Out" },
    { 50, "KENJI2", "Grand Theft Auto" },
    { 51, "KENJI3", "Deal Steal" },
    { 52, "KENJI4", "Shima" },
    { 53, "KENJI5", "Smack Down" },
    { 54, "RAY1", "Silence The Sneak" },
    { 55, "RAY2", "Arms Shortage" },
    { 56, "RAY3", "Evidence Dash" },
    { 57, "RAY4", "Gone Fishing" },
    { 58, "RAY5", "Plaster Blaster" },
    { 59, "RAY6", "Marked Man" },
    { 60, "LOVE1", "Liberator" },
    { 61, "LOVE2", "Waka-Gashira Wipeout!" },
    { 62, "LOVE3", "A Drop In The Ocean" },
    { 63, "YARD1", "Bling-Bling Scramble" },
    { 64, "YARD2", "Uzi Rider" },
    { 65, "YARD3", "Gangcar Round-Up" },
    { 66, "YARD4", "Kingdom Come" },
    { 67, "LOVE4", "Grand Theft Aero" },
    { 68, "LOVE5", "Escort Service" },
    { 69, "LOVE6", "Decoy" },
    { 70, "LOVE7", "Love's Disappearance" },
    { 71, "ASUSB1", "Bait" },
    { 72, "ASUSB2", "Espresso-2-Go!" },
    { 73, "ASUSB3", "S.A.M." },
    { 74, "HOOD1", "Uzi Money" },
    { 75, "HOOD2", "Toyminator" },
    { 76, "HOOD3", "Rigged To Blow" },
    { 77, "HOOD4", "Bullion Run" },
    { 78, "HOOD5", "Rumble" },
    { 79, "CAT1", "The Exchange" },
};
static const int g_G3MissionCount = (int)(sizeof(g_G3Missions) / sizeof(g_G3Missions[0]));

static const char* const g_G3Cutscenes[] =
{
    "A1_SS0", "A2_PP", "A3_SS", "A4_PDR", "A5_K2FT", "A6_BAIT", "A7_ETG", "A8_PS", "A9_ASD", "BET", "C1_TEX", "D1_STOG", "D2_KK", "D3_ADO", "D4_GTA", "D4_GTA2", "D5_ES", "D6_STS", "D7_MLD", "EL_PH1", "EL_PH2", "EL_PH3", "EL_PH4", "END", "HD_PH1", "HD_PH2", "HD_PH3", "HD_PH4", "HD_PH5", "J0_DM2", "J1_LFL", "J2_KCL", "J3_VH", "J4_ETH", "J5_DST", "J6_TBJ", "JB", "K1_KBO", "K2_GIS", "K3_DS", "K4_SHI", "K4_SHI2", "K5_SD", "L1_LG", "L2_DSB", "L3_DM", "L4_PAP", "L5_TFB", "MT_PH1", "MT_PH2", "MT_PH3", "MT_PH4", "R0_PDR2", "R1_SW", "R2_AP", "R3_ED", "R4_GF", "R5_PB", "R6_MM", "S0_MAS", "S1_PF", "S2_CTG", "S2_CTG2", "S3_RTC", "S4_BDBA", "S4_BDBB", "S4_BDBD", "S5_LRQ", "S5_LRQB", "S5_LRQC", "T1_TOL", "T2_TPU", "T3_MAS", "T4_TAT", "T5_BF", "YD_PH1", "YD_PH2", "YD_PH3", "YD_PH4"
};
static const int g_G3CutsceneCount = (int)(sizeof(g_G3Cutscenes) / sizeof(g_G3Cutscenes[0]));

// The Vice City layer (src/vc/vc_layer.cpp) is compiled a second time for GTA III (src/gta3/g3_layer.cpp): it reads
// its game data under these names.
typedef G3Mission VCMission;
#define g_VCMissions      g_G3Missions
#define g_VCMissionCount  g_G3MissionCount
#define g_VCCutscenes     g_G3Cutscenes
#define g_VCCutsceneCount g_G3CutsceneCount

struct VCPoint { float x, y, z, heading; const char* name; };
// 016D restart_if_busted_at (GTA III main.scm: Portland, Staunton, Shoreside police)
static const VCPoint g_VCPoliceRestarts[] =
{
    {  1143.9f, -675.2f, 14.9f, 0.0f, "Portland Police" },
    {   340.3f, -1123.4f, 25.0f, 0.0f, "Staunton Police" },
    { -1259.5f,  -44.5f, 58.9f, 0.0f, "Shoreside Police" },
};

static inline const char* VC_MissionTitle(const char* script)
{
    for(int i = 0; i < g_G3MissionCount; ++i) if(!strcasecmp(g_G3Missions[i].script, script)) return g_G3Missions[i].title;
    return nullptr;
}
